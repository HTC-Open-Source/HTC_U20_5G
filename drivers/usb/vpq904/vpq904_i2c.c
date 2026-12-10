#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/regmap.h>
#include <linux/soc/qcom/fsa4480-i2c.h>

#include <vpq904/vpq904_i2c.h>


static const struct regmap_config vpq904_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x17,
};

struct vpq904_priv vpq_priv;

void vpq904_switch_mode(struct vpq904_priv *vpq_priv, enum fsa_function event)
{
	if (vpq_priv == NULL)
        return;

    switch (event) {
		case FSA_USBC_ORIENTATION_CC1:
		case FSA_USBC_ORIENTATION_CC2:
			regmap_write(vpq_priv->regmap, VPQ904_DEVICE_ENABLE, 0xf5);
			dev_err(vpq_priv->dev, "%s switch vpq904 to 0xf5 -dp func \n", __func__);
			break;
		case FSA_USBC_DISPLAYPORT_DISCONNECTED:
			regmap_write(vpq_priv->regmap, VPQ904_DEVICE_ENABLE, 0xfb);
 			dev_err(vpq_priv->dev, "%s switch vpq904 to 0xfb -usb func \n", __func__);
			break;
        default:
            break;
	}
}
EXPORT_SYMBOL(vpq904_switch_mode);

static int vpq904_probe(struct i2c_client *i2c,
			 const struct i2c_device_id *id)
{
	int rc = 0;

	vpq_priv.dev = &i2c->dev;

    dev_err(vpq_priv.dev, "%s vpq904_probe\n", __func__);

	vpq_priv.regmap = devm_regmap_init_i2c(i2c, &vpq904_regmap_config);
	if (IS_ERR_OR_NULL(vpq_priv.regmap)) {
		dev_err(vpq_priv.dev, "%s: Failed to initialize regmap: %d\n",
			__func__, rc);
		if (!vpq_priv.regmap) {
			rc = -EINVAL;
			goto regmap_err;
		}
		rc = PTR_ERR(vpq_priv.regmap);
		goto regmap_err;
	}

	return 0;

regmap_err:
	return rc;
}


static int vpq904_remove(struct i2c_client *i2c)
{
	return 0;
}


static const struct of_device_id vpq904_i2c_dt_match[] = {
	{
		.compatible = "qcom,vpq904-i2c",
	},
	{}
};

static struct i2c_driver vpq904_i2c_driver = {
	.driver = {
		.name = "vpq904-driver",
		.of_match_table = vpq904_i2c_dt_match,
	},
	.probe = vpq904_probe,
	.remove = vpq904_remove,
};

static int __init vpq904_init(void)
{
	int rc;

	rc = i2c_add_driver(&vpq904_i2c_driver);
	if (rc)
		pr_err("vpq904: Failed to register I2C driver: %d\n", rc);

	return rc;
}
module_init(vpq904_init);

static void __exit vpq904_exit(void)
{
	i2c_del_driver(&vpq904_i2c_driver);
}
module_exit(vpq904_exit);

MODULE_DESCRIPTION("VPQ904 I2C driver");
MODULE_AUTHOR("fengchaochao@wingtech.com");
MODULE_LICENSE("GPL v2");



