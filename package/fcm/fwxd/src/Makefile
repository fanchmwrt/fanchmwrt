OBJS:=fwx_user.o fwx_netlink.o fwx_ubus.o fwx_stat.o fwx_config.o fwx_feature.o fwx_feature_online.o fwx_custom_feature.o fwx_utils.o main.o  fwx_app_filter.o fwx_mac_filter.o fwx_record.o fwx_common.o fwx_system.o fwx_network.o fwx_firewall.o fwx_wireless.o fwx_ddns.o check_main.o
OBJS += fwx_user_summary.o fwx_fastnat.o fwx_rule_users.o fwx_interfaces.o fwx_interface_status.o fwx_ipv6.o fwx_dhcp.o fwx_devices.o interface_config.o
OBJS += fwx_oui.o
EXEC:=fwxd
all: $(OBJS)
	$(CC) -o $(EXEC) $(OBJS) $(LIBS)
fwx_oui.o: fwx_oui.h fwx_oui_data.h
fwx_user.o fwx_ubus.o: fwx_user.h
fwx_user.o: fwx_oui.h
clean:
	rm $(EXEC) *.o
