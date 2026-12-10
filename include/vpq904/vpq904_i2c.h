#ifndef _VPQ904_I2C_H
#define _VPQ904_I2C_H

#include <linux/soc/qcom/fsa4480-i2c.h>

#define VPQ904_DEVICE_ENABLE 0x00
#define VPQ904_DEVICE_CHA_ES 0x01
#define VPQ904_DEVICE_CHA_OC 0x02
#define VPQ904_DEVICE_CHB_ES 0x03
#define VPQ904_DEVICE_CHB_OC 0x04
#define VPQ904_DEVICE_CHC_ES 0x05
#define VPQ904_DEVICE_CHC_OC 0x06
#define VPQ904_DEVICE_CHD_ES 0x07
#define VPQ904_DEVICE_CHD_OC 0x08

#define VPQ904_DEVICE_CHA_FGS 0x18
#define VPQ904_DEVICE_CHA_LPMC 0x19
#define VPQ904_DEVICE_CHB_FGS 0x1A
#define VPQ904_DEVICE_CHB_LPMC 0x1B
#define VPQ904_DEVICE_CHC_FGS 0x1C
#define VPQ904_DEVICE_CHC_LPMC 0x1D
#define VPQ904_DEVICE_CHD_FGS 0x1E
#define VPQ904_DEVICE_CHD_LPMC 0x1F

#define VPQ904_DEVICE_CHIP_VERSION 0x17


struct vpq904_priv {
	struct regmap *regmap;
	struct device *dev;
};

void vpq904_switch_mode(struct vpq904_priv *vpq_priv, enum fsa_function event);

#endif /* _VPQ904_I2C_H */