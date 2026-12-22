OBJS:=main.o urlfilter_config.o urlfilter_runtime.o urlfilter_users.o urlfilter_api.o urlfilter_ubus.o
all: urlfilterd
urlfilterd: $(OBJS)
	$(CC) -o $@ $(OBJS) $(LIBS)
clean:
	rm -f urlfilterd $(OBJS)
