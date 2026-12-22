OBJS:=main.o qos_config.o qos_apply.o qos_ubus.o

all: qosd

qosd: $(OBJS)
	$(CC) -o $@ $(OBJS) $(LIBS)

clean:
	rm -f qosd *.o
