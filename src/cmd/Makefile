ifeq ($(origin SRC_DIR),undefined)
$(error src/cmd/Makefile is a fragment, include it from the top-level Makefile)
endif

CMD_DIR = $(SRC_DIR)/cmd
LS_ELF  = $(BUILD_DIR)/ls.elf
CAT_ELF = $(BUILD_DIR)/cat.elf
RM_ELF  = $(BUILD_DIR)/rm.elf
MKDIR_ELF = $(BUILD_DIR)/mkdir.elf
MV_ELF  = $(BUILD_DIR)/mv.elf
RMDIR_ELF = $(BUILD_DIR)/rmdir.elf
TOUCH_ELF = $(BUILD_DIR)/touch.elf
ARP_ELF = $(BUILD_DIR)/arp.elf
PING_ELF = $(BUILD_DIR)/ping.elf
NSLOOKUP_ELF = $(BUILD_DIR)/nslookup.elf
DIG_ELF = $(BUILD_DIR)/dig.elf
WGET_ELF = $(BUILD_DIR)/wget.elf
IFCONFIG_ELF = $(BUILD_DIR)/ifconfig.elf
ROUTE_ELF = $(BUILD_DIR)/route.elf
NETSTAT_ELF = $(BUILD_DIR)/netstat.elf
HOSTS_ELF = $(BUILD_DIR)/hosts.elf
RESOLVCONF_ELF = $(BUILD_DIR)/resolvconf.elf
CPM_ELF = $(BUILD_DIR)/cpm.elf
SH_ELF  = $(BUILD_DIR)/sh.elf
SERVICE_ELF = $(BUILD_DIR)/service.elf
USER_CMD_NAMES = id whoami groups su passwd useradd userdel groupadd groupdel usermod
USER_CMD_ELFS  = $(addprefix $(BUILD_DIR)/,$(addsuffix .elf,$(USER_CMD_NAMES)))

CMD_SRCS_C = $(wildcard $(CMD_DIR)/*.c)
CMD_OBJS   = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(CMD_SRCS_C))
CMD_DEPS   = $(CMD_OBJS:.o=.d)

$(BUILD_DIR)/cmd/%.o: $(SRC_DIR)/cmd/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(CMD_DIR) -c -o $@ $<

$(LS_ELF): $(BUILD_DIR)/cmd/ls.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/ls.o -T $(USER_LD)

$(CAT_ELF): $(BUILD_DIR)/cmd/cat.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/cat.o -T $(USER_LD)

$(RM_ELF): $(BUILD_DIR)/cmd/rm.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/rm.o -T $(USER_LD)

$(MKDIR_ELF): $(BUILD_DIR)/cmd/mkdir.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/mkdir.o -T $(USER_LD)

$(MV_ELF): $(BUILD_DIR)/cmd/mv.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/mv.o -T $(USER_LD)

$(RMDIR_ELF): $(BUILD_DIR)/cmd/rmdir.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/rmdir.o -T $(USER_LD)

$(TOUCH_ELF): $(BUILD_DIR)/cmd/touch.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/touch.o -T $(USER_LD)

$(ARP_ELF): $(BUILD_DIR)/cmd/arp.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/arp.o -T $(USER_LD)

$(PING_ELF): $(BUILD_DIR)/cmd/ping.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/ping.o -T $(USER_LD)

$(NSLOOKUP_ELF): $(BUILD_DIR)/cmd/nslookup.o $(BUILD_DIR)/cmd/dns_cmd.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/nslookup.o $(BUILD_DIR)/cmd/dns_cmd.o -T $(USER_LD)

$(DIG_ELF): $(BUILD_DIR)/cmd/dig.o $(BUILD_DIR)/cmd/dns_cmd.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/dig.o $(BUILD_DIR)/cmd/dns_cmd.o -T $(USER_LD)

$(WGET_ELF): $(BUILD_DIR)/cmd/wget.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/wget.o -T $(USER_LD)

$(IFCONFIG_ELF): $(BUILD_DIR)/cmd/ifconfig.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/ifconfig.o -T $(USER_LD)

$(ROUTE_ELF): $(BUILD_DIR)/cmd/route.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/route.o -T $(USER_LD)

$(NETSTAT_ELF): $(BUILD_DIR)/cmd/netstat.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/netstat.o -T $(USER_LD)

$(HOSTS_ELF): $(BUILD_DIR)/cmd/hosts.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/hosts.o -T $(USER_LD)

$(RESOLVCONF_ELF): $(BUILD_DIR)/cmd/resolvconf.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/resolvconf.o -T $(USER_LD)

$(CPM_ELF): $(BUILD_DIR)/cmd/cpm.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/cpm.o -T $(USER_LD)

$(SH_ELF): $(BUILD_DIR)/cmd/sh.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/sh.o -T $(USER_LD)

$(SERVICE_ELF): $(BUILD_DIR)/cmd/service.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(BUILD_DIR)/cmd/service.o -T $(USER_LD)

$(USER_CMD_ELFS): $(BUILD_DIR)/%.elf: $(BUILD_DIR)/cmd/%.o $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $< -T $(USER_LD)
