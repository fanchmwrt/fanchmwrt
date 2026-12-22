# 独立网址过滤插件

组件为 `fwx_urlfilter/`（软件包 `kmod-fwx-urlfilter`、模块 `fwx_urlfilter.ko`）、`urlfilterd/` 和 `luci-app-fwx-urlfilter/`。界面注册在“行为管理 → 网址过滤”，使用原生 JavaScript 和页面内 CSS，支持普通 LuCI；不依赖其他项目 LuCI 包。服务不链接 `libfwx_common`，不调用 `fwxd` 的规则接口，不使用其 `rule_manager.lua` 或定时任务，内核也不依赖 `fwx.ko` 或 FWX 专有连接跟踪补丁。

默认关闭过滤，处理网关转发的 IPv4/IPv6 TCP 上行流量。路由器本机请求及旁路模式不在首版范围内。

## LAN 接口来源

在“高级设置 → 系统配置”选择三层设备。`urlfilterd` 直接读取 `/etc/config/fwx`，优先使用 `fwx.global.lan_ifname_list`，其次使用旧字段 `lan_ifname`。独立安装缺少系统配置时默认使用 `br-lan`。服务每 5 秒检查一次变化，无需重启。最多 16 个接口，设备名最多 15 字节。按完整设备名匹配，选择 `br-lan` 不会自动包含 `br-lan.10`。

在独立安装环境中也可在 `/etc/config/fwx` 的同一个 `global` 节中配置多个接口。

```uci
config global 'global'
    option lan_ifname 'br-lan'
    list lan_ifname_list 'br-lan'
    list lan_ifname_list 'br-lan.10'
```

升级前请将旧网址过滤插件中自定义的接口加入系统设置。旧 `urlfilter.global.lan_ifname` 不再读取，下一次保存网址过滤配置时清除。新旧客户端均不能通过网址过滤接口修改系统 LAN。

## 规则与匹配

- 最多 32 条规则；每条最多 512 个去重后的域名，每项最多 64 个 ASCII 字节，不含结尾 NUL。输入每行一个，可批量粘贴，不接受协议、端口、路径、通配符或正则；国际化域名应填写其 ASCII/Punycode 形式。
- 域名统一小写、去除末尾的点。例如 `example.com` 匹配自身及 `www.example.com`，不匹配 `notexample.com`。多个规则、多个域名之间为“或”：任一生效规则命中即丢弃请求包，不提供允许规则或优先级覆盖。
- 复用 `fwx/src/fwx_main.c` 的 HTTP Host/TLS SNI 解析思路，裁剪为独立提取函数，不提取 UA、URI 或 DNS。HTTP Host 去掉数字端口，域名比较不区分大小写。
- 用户范围沿用 `mode=1` 全部用户、`mode=2` 指定用户。非空 `mac_list` 表示多用户，最多 64 个 MAC；单用户可使用空列表与 `user_mac`。更新已有多用户规则必须显式提交 `mac_list`，避免旧客户端覆盖其范围；切回单用户使用空列表及有效 `user_mac`。
- 每条最多 16 个时间段，星期为周日 `0` 至周六 `6`。开始包含、结束不包含；开始等于结束表示所选星期全天；跨午夜时段后半部分按前一天的星期选择延续。

HTTPS 仅能匹配可见的 TLS SNI，不能读取加密路径。QUIC/HTTP3、ECH 隐藏的真实域名、明文 HTTP/2 和跨 TLS 记录的 ClientHello 不支持。解析器收集最多 8192 字节的连续 TCP 载荷，处理常见分段和重传重叠；不实现完整 TCP 乱序重组。待收集和已拦截连接共用最多 512 项缓存，收集超时 10 秒，拦截状态闲置超时 120 秒；资源不足时对完整单包仍尝试提取，不能解析的流量放行。已有加密连接不会凭空恢复 SNI，应以新连接验证新增或刚生效的域名规则。

## UCI、调度和内核下发

配置为 `/etc/config/urlfilter`，随包声明为升级保留配置。例如：

```uci
config global 'global'
    option enabled '1'

config rule
    option id '1'
    option name '示例规则'
    option enabled '1'
    option mode '2'
    list mac_list '02:11:22:33:44:55'
    list mac_list '02:11:22:33:44:66'
    list url 'example.com'
    list url 'example.org'
    list time_rule '127,00:00,00:00'
```

`time_rule` 为“星期位掩码,开始时间,结束时间”，位 `1 << weekday`，`127` 表示每天。ubus 使用易读的 `weekdays/start_time/end_time` 对象，服务负责转换。MAC 统一小写并去重。单用户地址保存为 `user_mac`，多用户保存为 UCI `list mac_list`；网址始终保存为 `list url`。

服务使用独立 uloop 定时器，每 5 秒检查时段和系统 LAN 配置。API 修改先验证整套候选配置，再使用 UCI 提交；当前生效规则通过独立的、带版本号和长度校验的二进制接口一次性写入 `/dev/fwx_urlfilter`（权限 `0600`），内核校验成功后以 RCU 替换整套规则。规则变化会使旧连接拦截缓存失效，未变化时不重复下发。模块尚未加载或下发失败时保留配置并显示 `applied=0`，后续定时重试。停止服务会尝试关闭本模块的过滤，不修改其他模块规则。

手工修改 `/etc/config/urlfilter` 后执行 `/etc/init.d/urlfilterd reload`，或调用 `reload_url_filter`。错误配置不会替换内存中最后一次有效配置。日志通过 `logread -e urlfilterd` 查看，`killall -SIGUSR2 urlfilterd` 循环调整日志级别；`SIGUSR1` 请求重读配置。

SFE、软件和硬件流量卸载可能绕过检查。服务只读取已知加速状态并提示，绝不自动修改加速 UCI、SFE 开关或防火墙。固件另有 NSS/PPE 等专用加速时也应由维护者核实转发路径；此检测不代表覆盖所有厂商加速机制。

## ubus 与终端数据

对象为 `urlfilterd`，统一方法为 `common`，请求 `{ "api": "接口名", "data": {} }`，成功码 `2000`、错误码 `4000`。保存成功但未能应用内核时仍返回 `code=2000`，同时明确 `data.saved=1`、`data.applied=0` 和错误说明，调用方必须区分保存与生效。

| API | 数据或返回说明 |
| --- | --- |
| `get_url_filter_config` | 返回全局开关、只读的 `lan_ifname_list` 和首项 `lan_ifname`、数量限制 |
| `set_url_filter_config` | 仅修改 `enabled`，忽略旧客户端提交的 LAN 字段 |
| `get_url_filter_rules` | 返回 `data.list` 摘要，含用户范围、时段、`url_count`、`active`；不附带完整网址列表，避免单次 ubus 响应过大 |
| `get_url_filter_rule` | 请求 `{ "id": 1 }`，返回 `data.rule` 完整规则及 `urls` 数组 |
| `add_url_filter_rule` | 请求规则字段，服务分配正整数 ID，返回 `data.id` |
| `update_url_filter_rule` | 请求 `id` 与要修改的字段，未提交字段保留 |
| `delete_url_filter_rule` | 请求 `{ "id": 1 }` |
| `get_url_filter_users` | 返回终端 `list` 和数据来源 |
| `get_url_filter_status` / `get_service_status` | 返回模块、应用状态、加速提示及内核计数 |
| `reload_url_filter` | 重新读取 UCI 并强制应用 |

完整规则字段为 `id`、`name`、`enabled`、`mode`、`mac_list`、可选 `user_mac/user_name`、`urls`、`time_rules`。时间对象示例：`{"weekdays":[1,2,3,4,5],"start_time":"08:00","end_time":"18:00"}`。

终端选择优先读取 `fwxd` 公开导出的 `/tmp/dev_list`，并用 `/tmp/dhcp.leases` 补充；昵称从现有 `/etc/config/user_info` 只读获取。没有 `fwxd` 时仍可从 DHCP 租约选择终端，过滤本身不依赖终端名单的刷新或在线状态。编辑时保留已配置但当前不在线的 MAC。服务不改写任何终端数据库或 `fwxd` 源码。

## 云代理

`fwx_agentd/src/urlfilter_api.c` 直接调用 `urlfilterd.common`，注册上述接口。`support_url_filter` 同时检测内核模块和独立 ubus 对象，不把安装界面等同于服务可用。初始配置上报新增 `set_url_filter_config` 快照，逐条获取详情后组装完整规则，避免单个 ubus 回复超过大小限制。

本地成功修改通过独立服务的异步通知队列提交给 `fwx_agent.forward`；云端下发由代理带 `no_forward=1`，独立服务据此禁止回传，防止循环。云代理未安装或不可达不会阻止本地保存和过滤；通知为尽力发送，离线变化可由代理后续的配置快照同步。云服务端与手机 App 仍需另外实现这些新接口。

## 构建与人工验收

在匹配目标固件与内核 ABI 的 OpenWrt 构建树中接入三个目录。选择 `luci-app-fwx-urlfilter` 会带入独立服务及内核包；服务编译需要内核包导出的 `urlfilter_proto.h`。单独编译时依次构建 `fwx_urlfilter`、`urlfilterd`、`luci-app-fwx-urlfilter`，通过 feed 接入时使用相应 `package/feeds/<feed名>/` 路径。IPK/APK 形式取决于目标固件，内核包不能跨 ABI 安装。

v2 协议在头部携带接口数量及设备名数组。请配套升级内核包和服务，重新加载模块或重启后确认 `applied=1`。状态接口顶层 `lan_ifname_list` 为系统所选接口，`kernel.lan_ifname_list` 为内核实际接收的接口。

内核状态可读 `/proc/net/fwx_urlfilter`，包含实际启用状态、配置代次、生效规则数、LAN 接口、拦截包数及收集失败数，不输出用户访问域名。

本次仅执行语法、构建关系和静态检查，未连接设备或运行功能测试。人工验收应覆盖：32 条规则及每条 512 项、64/65 字节边界、批量粘贴与去重、全体/单用户/多用户切换、普通 Host 与带端口 Host、TLS SNI 的完整及连续分段报文、子域边界、IPv4/IPv6、DNS 不触发、跨午夜与星期边界、模块重载和服务停止、无 fwxd 的 DHCP 回退、加速提示且不自动改配置、云代理双向调用与无循环上报。对未支持的 QUIC/ECH、乱序和跨 TLS 记录情况按上述协议边界验收。另外核对旧单接口配置、多接口热更新、未选 VLAN 排除、无系统配置回退和移动端规则卡片。
