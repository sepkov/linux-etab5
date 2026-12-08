ifeq ($(CONFIG_MTK_COMBO_WIFI),y)
    subdir-ccflags-y += -D MTK_WCN_BUILT_IN_DRIVER
endif

ifneq ($(filter CONSYS_%,$(subst ",,$(CONFIG_MTK_COMBO_CHIP))),)
	obj-y   +=  gen2/
endif
