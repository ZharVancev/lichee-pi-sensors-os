obj-m += tea5767_driver.o

KDIR ?= /home/zovar/lichee_project/buildroot/output/build/linux-6.12.43
CROSS_COMPILE_PATH ?= /home/zovar/lichee_project/buildroot/output/host/bin/arm-linux-

all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=arm CROSS_COMPILE=$(CROSS_COMPILE_PATH) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
