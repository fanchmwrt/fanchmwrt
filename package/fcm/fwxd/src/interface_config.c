// SPDX-License-Identifier: GPL-2.0-or-later
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include "interface_config.h"

static const char *const paths[] = {
    [NETWORK] = "/etc/config/network", [FIREWALL] = "/etc/config/firewall",
    [DHCP] = "/etc/config/dhcp", [WIRELESS] = "/etc/config/wireless",
    [LUCI] = "/etc/config/luci"
};

int load_network_config(struct interface_config *cfg)
{
    cfg->ctx = uci_alloc_context();
    if (!cfg->ctx || stat(paths[NETWORK], &cfg->original[NETWORK]))
        return -1;
    return uci_load(cfg->ctx, paths[NETWORK], &cfg->pkg[NETWORK]);
}

int load_interface_config(struct interface_config *cfg, bool deleting)
{
    if (load_network_config(cfg))
        return -1;
    for (int i = 0; i < CONFIG_COUNT; i++) {
        if (i == NETWORK)
            continue;
        bool optional = i != FIREWALL;
        if (optional && !deleting)
            continue;
        if (stat(paths[i], &cfg->original[i])) {
            if (optional && errno == ENOENT)
                continue;
            return -1;
        }
        if (uci_load(cfg->ctx, paths[i], &cfg->pkg[i]) != UCI_OK)
            return -1;
    }
    return 0;
}

struct staged_config {
    int fd;
    char backup[64];
    char next[64];
};

static int stage_file(char *path, struct uci_package *pkg, int source)
{
    int fd = mkstemp(path);
    if (fd < 0) {
        path[0] = 0;
        return -1;
    }
    FILE *file = fdopen(fd, "w");
    if (!file) {
        close(fd);
        return -1;
    }
    int ret = 0;
    if (pkg) {
        ret = uci_export(pkg->ctx, file, pkg, false);
    } else {
        char buf[4096];
        ssize_t n;
        while ((n = read(source, buf, sizeof(buf))) > 0) {
            if (fwrite(buf, 1, n, file) != (size_t)n) {
                ret = -1;
                break;
            }
        }
        if (n < 0)
            ret = -1;
    }
    if (ferror(file) || fflush(file) || fsync(fd))
        ret = -1;
    if (fclose(file))
        ret = -1;
    return ret;
}

static int stage_package(struct interface_config *cfg, int i, struct staged_config *s)
{
    const struct stat *old = &cfg->original[i];
    struct stat st;
    s->fd = open(paths[i], O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (s->fd < 0 || flock(s->fd, LOCK_EX | LOCK_NB) || fstat(s->fd, &st) ||
        !S_ISREG(st.st_mode) || st.st_ino != old->st_ino || st.st_dev != old->st_dev ||
        st.st_size != old->st_size || st.st_mtim.tv_sec != old->st_mtim.tv_sec ||
        st.st_mtim.tv_nsec != old->st_mtim.tv_nsec)
        return -1;

    strcpy(s->backup, "/etc/config/.fwx-old-XXXXXX");
    if (stage_file(s->backup, NULL, s->fd))
        return -1;
    strcpy(s->next, "/etc/config/.fwx-new-XXXXXX");
    if (stage_file(s->next, cfg->pkg[i], -1))
        return -1;
    if (chown(s->next, st.st_uid, st.st_gid) || chmod(s->next, st.st_mode & 0777))
        return -1;
    return 0;
}

static const char *save_packages(struct interface_config *cfg)
{
    struct staged_config files[CONFIG_COUNT] = {0};
    const char *error = "save_failed";
    int i;
    for (i = 0; i < CONFIG_COUNT; i++)
        files[i].fd = -1;
    for (i = 0; i < CONFIG_COUNT; i++)
        if (cfg->changed[i] && stage_package(cfg, i, &files[i]))
            goto done;

    for (i = 0; i < CONFIG_COUNT; i++) {
        if (!cfg->changed[i])
            continue;
        if (rename(files[i].next, paths[i])) {
            while (--i >= 0) {
                if (cfg->changed[i] && rename(files[i].backup, paths[i])) {
                    error = "restore_failed";
                    fprintf(stderr, "fwxd: failed to restore %s from %s\n", paths[i], files[i].backup);
                    files[i].backup[0] = 0;
                }
            }
            goto done;
        }
    }
    error = NULL;
done:
    for (i = 0; i < CONFIG_COUNT; i++) {
        if (files[i].fd >= 0)
            close(files[i].fd);
        if (files[i].backup[0])
            unlink(files[i].backup);
        if (files[i].next[0])
            unlink(files[i].next);
    }
    return error;
}

const char *apply_interface_config(struct interface_config *cfg)
{
    const char *error = save_packages(cfg);
    if (error)
        return error;
    int failed = 0;
    if (cfg->changed[FIREWALL])
        failed |= system("/etc/init.d/firewall reload");
    failed |= system("/etc/init.d/network reload");
    if (cfg->changed[DHCP] && !access("/etc/init.d/dnsmasq", X_OK))
        failed |= system("/etc/init.d/dnsmasq reload");
    if (cfg->changed[DHCP] && !access("/etc/init.d/odhcpd", X_OK))
        failed |= system("/etc/init.d/odhcpd reload");
    return failed ? "reload_failed" : NULL;
}

const char *apply_dhcp_config(struct interface_config *cfg)
{
    cfg->changed[DHCP] = true;
    const char *error = save_packages(cfg);
    if (error)
        return error;
    return system("/etc/init.d/dnsmasq reload") ? "reload_failed" : NULL;
}

const char *apply_wireless_config(struct interface_config *cfg)
{
    cfg->changed[WIRELESS] = true;
    const char *error = save_packages(cfg);
    if (error)
        return error;
    /* Allow the reply to reach clients before reconfiguring their AP. */
    return system("(sleep 2; /sbin/wifi reload) >/dev/null 2>&1 &") ? "reload_failed" : NULL;
}
