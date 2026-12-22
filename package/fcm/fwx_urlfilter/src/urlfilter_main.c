// SPDX-License-Identifier: GPL-2.0-or-later
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/ctype.h>
#include <linux/etherdevice.h>
#include <linux/hashtable.h>
#include <linux/ip.h>
#include <linux/netdevice.h>
#include <linux/jiffies.h>
#include <linux/err.h>
#include <linux/ipv6.h>
#include <linux/jhash.h>
#include <linux/miscdevice.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/proc_fs.h>
#include <linux/rcupdate.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/tcp.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/net_namespace.h>
#include "urlfilter_proto.h"
#include "urlfilter_dpi.h"

#define CAPTURE_SIZE 8192
#define CACHE_LIMIT 512
struct filter_rule {
    struct urlfilter_rule_header header;
    unsigned char (*macs)[ETH_ALEN];
    char (*urls)[URLFILTER_URL_LEN + 1];
};
struct filter_config {
    struct urlfilter_header header;
    struct filter_rule *rules;
};
struct flow_key {
    unsigned char src[16], dst[16], mac[ETH_ALEN];
    __be16 sport, dport;
    unsigned char family;
};
struct packet_info {
    struct flow_key key;
    unsigned int offset, length;
    u32 sequence;
    int syn;
};
struct flow_entry {
    struct hlist_node node;
    struct flow_key key;
    u32 generation, next_seq;
    unsigned long expires;
    unsigned int used;
    int blocked;
    unsigned char *data;
};
static struct filter_config __rcu *active_config;
static DEFINE_MUTEX(config_lock);
static DEFINE_SPINLOCK(cache_lock);
static DEFINE_HASHTABLE(flow_cache, 8);
static unsigned int cache_count;
static atomic_t generation = ATOMIC_INIT(0);
static atomic64_t blocked_packets = ATOMIC64_INIT(0);
static atomic64_t capture_failures = ATOMIC64_INIT(0);
static struct delayed_work cache_work;
static struct proc_dir_entry *status_entry;
static void cache_prune_generation(u32 config_generation);

static void config_free(struct filter_config *config)
{
    unsigned int i;
    if (!config) return;
    for (i = 0; config->rules && i < config->header.rule_count; i++) {
        kvfree(config->rules[i].macs);
        kvfree(config->rules[i].urls);
    }
    kfree(config->rules);
    kfree(config);
}

static struct filter_config *config_parse(const unsigned char *data, size_t length)
{
    struct filter_config *config;
    size_t offset = sizeof(struct urlfilter_header), size;
    unsigned int i, j, k;
    if (length < offset) return ERR_PTR(-EINVAL);
    config = kzalloc(sizeof(*config), GFP_KERNEL);
    if (!config) return ERR_PTR(-ENOMEM);
    memcpy(&config->header, data, offset);
    if (config->header.magic != URLFILTER_MAGIC || config->header.version != URLFILTER_VERSION ||
        config->header.length != length || config->header.enabled > 1 ||
        config->header.rule_count > URLFILTER_MAX_RULES ||
        !config->header.lan_count || config->header.lan_count > URLFILTER_MAX_LANS) goto invalid;
    for (i = 0; i < config->header.lan_count; i++) {
        const char *name = config->header.lan_ifnames[i];
        if (!memchr(name, 0, sizeof(config->header.lan_ifnames[i])) ||
            !*name || !strcmp(name, "lo") || !strcmp(name, ".") || !strcmp(name, "..") ||
            strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-") != strlen(name))
            goto invalid;
    }
    config->rules = kcalloc(max_t(u32, config->header.rule_count, 1), sizeof(*config->rules), GFP_KERNEL);
    if (!config->rules) goto memory;
    for (i = 0; i < config->header.rule_count; i++) {
        struct filter_rule *rule = &config->rules[i];
        if (length - offset < sizeof(rule->header)) goto invalid;
        memcpy(&rule->header, data + offset, sizeof(rule->header));
        offset += sizeof(rule->header);
        if (!rule->header.id || (rule->header.mode != 1 && rule->header.mode != 2) ||
            rule->header.mac_count > URLFILTER_MAX_MACS || !rule->header.url_count ||
            rule->header.url_count > URLFILTER_MAX_URLS ||
            (rule->header.mode == 1 && rule->header.mac_count) ||
            (rule->header.mode == 2 && !rule->header.mac_count)) goto invalid;
        size = rule->header.mac_count * ETH_ALEN;
        if (size > length - offset) goto invalid;
        if (size) {
            rule->macs = kvmalloc(size, GFP_KERNEL);
            if (!rule->macs) goto memory;
            memcpy(rule->macs, data + offset, size);
        }
        offset += size;
        size = rule->header.url_count * (URLFILTER_URL_LEN + 1);
        if (size > length - offset) goto invalid;
        rule->urls = kvmalloc(size, GFP_KERNEL);
        if (!rule->urls) goto memory;
        memcpy(rule->urls, data + offset, size);
        offset += size;
        for (j = 0; j < rule->header.url_count; j++) {
            if (!rule->urls[j][0] || !memchr(rule->urls[j], 0, URLFILTER_URL_LEN + 1)) goto invalid;
            for (k = 0; rule->urls[j][k]; k++) {
                unsigned char c = rule->urls[j][k];
                if (!isalnum(c) && c != '-' && c != '.') goto invalid;
                rule->urls[j][k] = tolower(c);
            }
        }
    }
    if (offset != length) goto invalid;
    return config;
invalid:
    config_free(config);
    return ERR_PTR(-EINVAL);
memory:
    config_free(config);
    return ERR_PTR(-ENOMEM);
}

static ssize_t config_write(struct file *file, const char __user *buffer, size_t count, loff_t *position)
{
    unsigned char *data;
    struct filter_config *config, *old;
    (void)file;
    (void)position;
    if (!count || count > URLFILTER_MAX_CONFIG) return -E2BIG;
    data = vmalloc(count);
    if (!data) return -ENOMEM;
    if (copy_from_user(data, buffer, count)) { vfree(data); return -EFAULT; }
    config = config_parse(data, count);
    vfree(data);
    if (IS_ERR(config)) return PTR_ERR(config);
    mutex_lock(&config_lock);
    config->header.generation = atomic_inc_return(&generation);
    old = rcu_dereference_protected(active_config, lockdep_is_held(&config_lock));
    rcu_assign_pointer(active_config, config);
    synchronize_rcu();
    cache_prune_generation(config->header.generation);
    config_free(old);
    mutex_unlock(&config_lock);
    return count;
}

static const struct file_operations config_ops = {
    .owner = THIS_MODULE,
    .write = config_write,
};
static struct miscdevice config_device = {
    .minor = MISC_DYNAMIC_MINOR, .name = "fwx_urlfilter", .fops = &config_ops, .mode = 0600
};

static void cache_remove(struct flow_entry *entry)
{
    hash_del(&entry->node);
    kfree(entry->data);
    kfree(entry);
    cache_count--;
}

static void cache_prune_generation(u32 config_generation)
{
    struct flow_entry *entry;
    struct hlist_node *next;
    unsigned int bucket;
    spin_lock_bh(&cache_lock);
    hash_for_each_safe(flow_cache, bucket, next, entry, node)
        if (entry->generation != config_generation) cache_remove(entry);
    spin_unlock_bh(&cache_lock);
}

static struct flow_entry *cache_find(const struct flow_key *key, u32 config_generation)
{
    struct flow_entry *entry;
    u32 hash = jhash(key, sizeof(*key), 0);
    hash_for_each_possible(flow_cache, entry, node, hash) {
        if (memcmp(&entry->key, key, sizeof(*key))) continue;
        if (entry->generation != config_generation || time_after_eq(jiffies, entry->expires)) {
            cache_remove(entry);
            return NULL;
        }
        return entry;
    }
    return NULL;
}

static struct flow_entry *cache_create(const struct packet_info *packet, u32 config_generation, int blocked)
{
    struct flow_entry *entry;
    if (cache_count >= CACHE_LIMIT) {
        struct flow_entry *item, *victim = NULL;
        unsigned int bucket;
        hash_for_each(flow_cache, bucket, item, node) {
            if (item->blocked && (!victim || time_before(item->expires, victim->expires))) victim = item;
        }
        if (!victim) return NULL;
        cache_remove(victim);
    }
    entry = kzalloc(sizeof(*entry), GFP_ATOMIC);
    if (!entry) return NULL;
    if (!blocked) {
        entry->data = kmalloc(CAPTURE_SIZE, GFP_ATOMIC);
        if (!entry->data) { kfree(entry); return NULL; }
    }
    entry->key = packet->key;
    entry->generation = config_generation;
    entry->next_seq = packet->sequence;
    entry->blocked = blocked;
    entry->expires = jiffies + (blocked ? 120 : 10) * HZ;
    hash_add(flow_cache, &entry->node, jhash(&entry->key, sizeof(entry->key), 0));
    cache_count++;
    return entry;
}

static int capture_host(struct sk_buff *skb, const struct packet_info *packet, u32 config_generation, char host[254])
{
    struct flow_entry *entry;
    unsigned char prefix[8];
    unsigned int skip = 0, length;
    int result = -1;
    spin_lock_bh(&cache_lock);
    entry = cache_find(&packet->key, config_generation);
    if (entry && packet->syn) { cache_remove(entry); entry = NULL; }
    if (entry && entry->blocked) {
        entry->expires = jiffies + 120 * HZ;
        result = 2;
        goto done;
    }
    if (!packet->length) goto done;
    if (!entry) {
        length = min_t(unsigned int, sizeof(prefix), packet->length);
        if (skb_copy_bits(skb, packet->offset, prefix, length) ||
            !urlfilter_payload_start(prefix, length)) goto done;
        entry = cache_create(packet, config_generation, 0);
        if (!entry) {
            unsigned char *data;
            atomic64_inc(&capture_failures);
            spin_unlock_bh(&cache_lock);
            length = min_t(unsigned int, packet->length, CAPTURE_SIZE);
            data = kmalloc(length, GFP_ATOMIC);
            if (!data) return -1;
            result = skb_copy_bits(skb, packet->offset, data, length) ? -1 :
                urlfilter_parse_host(data, length, host);
            kfree(data);
            return result == 1 ? -1 : result;
        }
    }
    if ((s32)(packet->sequence - entry->next_seq) > 0) goto discard;
    skip = entry->next_seq - packet->sequence;
    if (skip >= packet->length) { result = 1; goto done; }
    length = packet->length - skip;
    if (length > CAPTURE_SIZE - entry->used ||
        skb_copy_bits(skb, packet->offset + skip, entry->data + entry->used, length)) goto discard;
    entry->used += length;
    entry->next_seq += length;
    result = urlfilter_parse_host(entry->data, entry->used, host);
    if (result != 1) cache_remove(entry);
    goto done;
discard:
    atomic64_inc(&capture_failures);
    cache_remove(entry);
done:
    spin_unlock_bh(&cache_lock);
    return result;
}

static void mark_blocked(const struct packet_info *packet, u32 config_generation)
{
    struct flow_entry *entry;
    spin_lock_bh(&cache_lock);
    entry = cache_find(&packet->key, config_generation);
    if (!entry) entry = cache_create(packet, config_generation, 1);
    if (entry) {
        entry->blocked = 1;
        kfree(entry->data);
        entry->data = NULL;
        entry->expires = jiffies + 120 * HZ;
    }
    spin_unlock_bh(&cache_lock);
}

static void cache_expire(struct work_struct *work)
{
    struct flow_entry *entry;
    struct hlist_node *next;
    unsigned int bucket;
    (void)work;
    spin_lock_bh(&cache_lock);
    hash_for_each_safe(flow_cache, bucket, next, entry, node)
        if (time_after_eq(jiffies, entry->expires)) cache_remove(entry);
    spin_unlock_bh(&cache_lock);
    schedule_delayed_work(&cache_work, 10 * HZ);
}

static int packet_parse(struct sk_buff *skb, struct packet_info *packet)
{
    struct iphdr ip_buffer, *ip;
    struct tcphdr tcp_buffer, *tcp;
    int network = skb_network_offset(skb), offset;
    unsigned int end, tcp_length;
    const struct ethhdr *ethernet;
    memset(packet, 0, sizeof(*packet));
    if (network < 0) return -1;
    if (!skb_mac_header_was_set(skb)) return -1;
    ethernet = eth_hdr(skb);
    if ((unsigned char *)ethernet < skb->head ||
        (unsigned char *)(ethernet + 1) > skb_tail_pointer(skb)) return -1;
    memcpy(packet->key.mac, ethernet->h_source, ETH_ALEN);
    if (skb->protocol == htons(ETH_P_IP)) {
        ip = skb_header_pointer(skb, network, sizeof(ip_buffer), &ip_buffer);
        if (!ip || ip->version != 4 || ip->ihl < 5 || ip->protocol != IPPROTO_TCP || ip_is_fragment(ip)) return -1;
        end = network + ntohs(ip->tot_len);
        offset = network + ip->ihl * 4;
        memcpy(packet->key.src, &ip->saddr, 4);
        memcpy(packet->key.dst, &ip->daddr, 4);
        packet->key.family = 4;
    } else if (IS_ENABLED(CONFIG_IPV6) && skb->protocol == htons(ETH_P_IPV6)) {
        struct ipv6hdr ipv6_buffer, *ipv6;
        unsigned char next_header;
        __be16 fragment = 0;
        ipv6 = skb_header_pointer(skb, network, sizeof(ipv6_buffer), &ipv6_buffer);
        if (!ipv6 || ipv6->version != 6 || !ipv6->payload_len) return -1;
        end = network + sizeof(*ipv6) + ntohs(ipv6->payload_len);
        next_header = ipv6->nexthdr;
        offset = ipv6_skip_exthdr(skb, network + sizeof(*ipv6), &next_header, &fragment);
        if (offset < 0 || fragment || next_header != IPPROTO_TCP) return -1;
        memcpy(packet->key.src, &ipv6->saddr, 16);
        memcpy(packet->key.dst, &ipv6->daddr, 16);
        packet->key.family = 6;
    } else return -1;
    if (end > skb->len || offset < network || (unsigned int)offset > end || end - offset < sizeof(tcp_buffer)) return -1;
    tcp = skb_header_pointer(skb, offset, sizeof(tcp_buffer), &tcp_buffer);
    if (!tcp || tcp->doff < 5) return -1;
    tcp_length = tcp->doff * 4;
    if (tcp_length > end - offset) return -1;
    packet->key.sport = tcp->source;
    packet->key.dport = tcp->dest;
    packet->offset = offset + tcp_length;
    packet->length = end - packet->offset;
    packet->sequence = ntohl(tcp->seq) + (tcp->syn ? 1 : 0);
    packet->syn = tcp->syn && !tcp->ack;
    return 0;
}

static int domain_blocked(const struct filter_config *config, const unsigned char *mac, const char *host)
{
    unsigned int i, j;
    size_t host_length = strlen(host);
    for (i = 0; i < config->header.rule_count; i++) {
        const struct filter_rule *rule = &config->rules[i];
        if (rule->header.mode == 2) {
            for (j = 0; j < rule->header.mac_count; j++)
                if (ether_addr_equal(rule->macs[j], mac)) break;
            if (j == rule->header.mac_count) continue;
        }
        for (j = 0; j < rule->header.url_count; j++) {
            size_t length = strlen(rule->urls[j]);
            if (host_length >= length && !memcmp(host + host_length - length, rule->urls[j], length) &&
                (host_length == length || host[host_length - length - 1] == '.')) return 1;
        }
    }
    return 0;
}

static bool lan_matches(const struct urlfilter_header *header, const char *name)
{
    unsigned int i;
    for (i = 0; i < header->lan_count; i++)
        if (!strcmp(name, header->lan_ifnames[i]))
            return true;
    return false;
}

static unsigned int filter_hook(void *private, struct sk_buff *skb, const struct nf_hook_state *state)
{
    struct filter_config *config;
    struct packet_info packet;
    char host[254];
    unsigned int verdict = NF_ACCEPT;
    int result;
    (void)private;
    rcu_read_lock();
    config = rcu_dereference(active_config);
    if (!config || !config->header.enabled || !state->in ||
        !lan_matches(&config->header, state->in->name) || packet_parse(skb, &packet)) goto done;
    result = capture_host(skb, &packet, config->header.generation, host);
    if (result == 2 || (!result && domain_blocked(config, packet.key.mac, host))) {
        if (!result) mark_blocked(&packet, config->header.generation);
        atomic64_inc(&blocked_packets);
        verdict = NF_DROP;
    }
done:
    rcu_read_unlock();
    return verdict;
}

static struct nf_hook_ops filter_hooks[] = {
    {.hook = filter_hook, .pf = NFPROTO_IPV4, .hooknum = NF_INET_FORWARD, .priority = NF_IP_PRI_FILTER - 1},
#if IS_ENABLED(CONFIG_IPV6)
    {.hook = filter_hook, .pf = NFPROTO_IPV6, .hooknum = NF_INET_FORWARD, .priority = NF_IP6_PRI_FILTER - 1},
#endif
};

static int status_show(struct seq_file *file, void *value)
{
    struct filter_config *config;
    unsigned int i;
    (void)value;
    rcu_read_lock();
    config = rcu_dereference(active_config);
    seq_printf(file, "enabled %u\ngeneration %u\nactive_rules %u\nlan_ifname %s\nblocked_packets %lld\ncapture_failures %lld\n",
        config ? config->header.enabled : 0, config ? config->header.generation : 0,
        config ? config->header.rule_count : 0, config ? config->header.lan_ifnames[0] : "-",
        (long long)atomic64_read(&blocked_packets), (long long)atomic64_read(&capture_failures));
    if (config) {
        seq_puts(file, "lan_ifname_list ");
        for (i = 0; i < config->header.lan_count; i++)
            seq_printf(file, "%s%s", i ? "," : "", config->header.lan_ifnames[i]);
        seq_putc(file, '\n');
    }
    rcu_read_unlock();
    return 0;
}
static int status_open(struct inode *inode, struct file *file) { (void)inode; return single_open(file, status_show, NULL); }
static const struct proc_ops status_ops = {
    .proc_open = status_open, .proc_read = seq_read, .proc_lseek = seq_lseek, .proc_release = single_release
};

static int __init filter_init(void)
{
    int result = misc_register(&config_device);
    if (result) return result;
    result = nf_register_net_hooks(&init_net, filter_hooks, ARRAY_SIZE(filter_hooks));
    if (result) { misc_deregister(&config_device); return result; }
    status_entry = proc_create("fwx_urlfilter", 0440, init_net.proc_net, &status_ops);
    if (!status_entry) {
        nf_unregister_net_hooks(&init_net, filter_hooks, ARRAY_SIZE(filter_hooks));
        misc_deregister(&config_device);
        return -ENOMEM;
    }
    INIT_DELAYED_WORK(&cache_work, cache_expire);
    schedule_delayed_work(&cache_work, 10 * HZ);
    return 0;
}

static void __exit filter_exit(void)
{
    struct filter_config *old;
    struct flow_entry *entry;
    struct hlist_node *next;
    unsigned int bucket;
    nf_unregister_net_hooks(&init_net, filter_hooks, ARRAY_SIZE(filter_hooks));
    misc_deregister(&config_device);
    proc_remove(status_entry);
    cancel_delayed_work_sync(&cache_work);
    mutex_lock(&config_lock);
    old = rcu_dereference_protected(active_config, lockdep_is_held(&config_lock));
    RCU_INIT_POINTER(active_config, NULL);
    synchronize_rcu();
    config_free(old);
    mutex_unlock(&config_lock);
    hash_for_each_safe(flow_cache, bucket, next, entry, node) cache_remove(entry);
}
module_init(filter_init);
module_exit(filter_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Independent HTTP Host and TLS SNI domain filter");
