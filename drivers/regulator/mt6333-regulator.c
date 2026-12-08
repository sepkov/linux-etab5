// SPDX-License-Identifier: GPL-2.0
//
// Regulator driver for MediaTek MT6333 companion PMIC (I2C)
// Provides VCORE (SoC/GPU core buck) and VMEM (LPDDR2/3 EMI buck).

#include <linux/err.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/regulator/of_regulator.h>

#define MT6333_CID0			0x00
#define MT6333_CID0_VAL			0x93

#define MT6333_VCORE_CON17		0x68
#define MT6333_VCORE_CON20		0x6b /* VCORE_VOSEL */
#define MT6333_VCORE_CON21		0x6c /* VCORE_VOSEL_ON */
#define MT6333_VCORE_CON23		0x6e /* NI_VCORE_VOSEL */

#define MT6333_VMEM_CON9		0x80
#define MT6333_VMEM_CON12		0x81 /* VMEM_VOSEL */
#define MT6333_VMEM_CON13		0x82 /* VMEM_VOSEL_ON */
#define MT6333_VMEM_CON15		0x84 /* NI_VMEM_VOSEL */

#define MT6333_BUCK_EN_MASK		BIT(1)
#define MT6333_BUCK_QI_EN_MASK		BIT(3)
#define MT6333_BUCK_VOSEL_MASK		0x7f

#define MT6333_BUCK_MIN_UV		700000
#define MT6333_BUCK_STEP_UV		6250
#define MT6333_BUCK_N_VOLTAGES		128
#define MT6333_BUCK_RAMP_DELAY		12500

enum {
	MT6333_ID_VCORE = 0,
	MT6333_ID_VMEM,
	MT6333_MAX_REGULATORS,
};

struct mt6333_regulator_info {
	struct regulator_desc desc;
	u8 vsel_on_reg;
	u8 ni_vsel_reg;
	u8 qi_en_reg;
	u8 qi_en_mask;
};

static const struct regmap_config mt6333_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
	.cache_type = REGCACHE_NONE,
};

static int mt6333_set_voltage_sel(struct regulator_dev *rdev, unsigned int sel)
{
	const struct mt6333_regulator_info *info = rdev_get_drvdata(rdev);
	int ret;

	/* Update both SW (VOSEL) and HW-active (VOSEL_ON) selectors. */
	ret = regmap_update_bits(rdev->regmap, info->vsel_on_reg,
				 rdev->desc->vsel_mask, sel);
	if (ret)
		return ret;

	return regmap_update_bits(rdev->regmap, rdev->desc->vsel_reg,
				  rdev->desc->vsel_mask, sel);
}

static int mt6333_get_voltage_sel(struct regulator_dev *rdev)
{
	const struct mt6333_regulator_info *info = rdev_get_drvdata(rdev);
	unsigned int val;
	int ret;

	ret = regmap_read(rdev->regmap, info->ni_vsel_reg, &val);
	if (ret)
		return ret;

	return val & rdev->desc->vsel_mask;
}

static int mt6333_is_enabled(struct regulator_dev *rdev)
{
	const struct mt6333_regulator_info *info = rdev_get_drvdata(rdev);
	unsigned int val;
	int ret;

	ret = regmap_read(rdev->regmap, info->qi_en_reg, &val);
	if (ret)
		return ret;

	return (val & info->qi_en_mask) ? 1 : 0;
}

static const struct regulator_ops mt6333_buck_ops = {
	.list_voltage = regulator_list_voltage_linear,
	.map_voltage = regulator_map_voltage_linear,
	.set_voltage_sel = mt6333_set_voltage_sel,
	.get_voltage_sel = mt6333_get_voltage_sel,
	.set_voltage_time_sel = regulator_set_voltage_time_sel,
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = mt6333_is_enabled,
};

static const struct mt6333_regulator_info mt6333_regulators[MT6333_MAX_REGULATORS] = {
	[MT6333_ID_VCORE] = {
		.desc = {
			.name = "vcore",
			.of_match = of_match_ptr("buck-vcore"),
			.regulators_node = of_match_ptr("regulators"),
			.ops = &mt6333_buck_ops,
			.type = REGULATOR_VOLTAGE,
			.id = MT6333_ID_VCORE,
			.owner = THIS_MODULE,
			.n_voltages = MT6333_BUCK_N_VOLTAGES,
			.min_uV = MT6333_BUCK_MIN_UV,
			.uV_step = MT6333_BUCK_STEP_UV,
			.ramp_delay = MT6333_BUCK_RAMP_DELAY,
			.enable_reg = MT6333_VCORE_CON17,
			.enable_mask = MT6333_BUCK_EN_MASK,
			.vsel_reg = MT6333_VCORE_CON20,
			.vsel_mask = MT6333_BUCK_VOSEL_MASK,
		},
		.vsel_on_reg = MT6333_VCORE_CON21,
		.ni_vsel_reg = MT6333_VCORE_CON23,
		.qi_en_reg = MT6333_VCORE_CON17,
		.qi_en_mask = MT6333_BUCK_QI_EN_MASK,
	},
	[MT6333_ID_VMEM] = {
		.desc = {
			.name = "vmem",
			.of_match = of_match_ptr("buck-vmem"),
			.regulators_node = of_match_ptr("regulators"),
			.ops = &mt6333_buck_ops,
			.type = REGULATOR_VOLTAGE,
			.id = MT6333_ID_VMEM,
			.owner = THIS_MODULE,
			.n_voltages = MT6333_BUCK_N_VOLTAGES,
			.min_uV = MT6333_BUCK_MIN_UV,
			.uV_step = MT6333_BUCK_STEP_UV,
			.ramp_delay = MT6333_BUCK_RAMP_DELAY,
			.enable_reg = MT6333_VMEM_CON9,
			.enable_mask = MT6333_BUCK_EN_MASK,
			.vsel_reg = MT6333_VMEM_CON12,
			.vsel_mask = MT6333_BUCK_VOSEL_MASK,
		},
		.vsel_on_reg = MT6333_VMEM_CON13,
		.ni_vsel_reg = MT6333_VMEM_CON15,
		.qi_en_reg = MT6333_VMEM_CON9,
		.qi_en_mask = MT6333_BUCK_QI_EN_MASK,
	},
};

static int mt6333_i2c_probe(struct i2c_client *i2c)
{
	struct regmap *regmap;
	unsigned int cid;
	int i, ret;

	regmap = devm_regmap_init_i2c(i2c, &mt6333_regmap_config);
	if (IS_ERR(regmap))
		return dev_err_probe(&i2c->dev, PTR_ERR(regmap),
				     "Failed to initialize regmap\n");

	ret = regmap_read(regmap, MT6333_CID0, &cid);
	if (ret)
		return dev_err_probe(&i2c->dev, ret,
				     "Failed to read MT6333 CID0\n");

	if (cid != MT6333_CID0_VAL)
		return dev_err_probe(&i2c->dev, -ENODEV,
				     "Unexpected MT6333 CID0: 0x%02x\n", cid);

	for (i = 0; i < MT6333_MAX_REGULATORS; i++) {
		struct regulator_config config = {
			.dev = &i2c->dev,
			.regmap = regmap,
			.driver_data = (void *)&mt6333_regulators[i],
		};
		struct regulator_dev *rdev;

		rdev = devm_regulator_register(&i2c->dev,
					       &mt6333_regulators[i].desc,
					       &config);
		if (IS_ERR(rdev))
			return dev_err_probe(&i2c->dev, PTR_ERR(rdev),
					     "Failed to register %s regulator\n",
					     mt6333_regulators[i].desc.name);
	}

	dev_info(&i2c->dev, "MT6333 companion PMIC (CID 0x%02x) initialized\n", cid);
	return 0;
}

static const struct i2c_device_id mt6333_i2c_id[] = {
	{ .name = "mt6333" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, mt6333_i2c_id);

static const struct of_device_id mt6333_dt_ids[] = {
	{ .compatible = "mediatek,mt6333-regulator" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6333_dt_ids);

static struct i2c_driver mt6333_regulator_driver = {
	.driver = {
		.name = "mt6333-regulator",
		.of_match_table = mt6333_dt_ids,
	},
	.probe = mt6333_i2c_probe,
	.id_table = mt6333_i2c_id,
};
module_i2c_driver(mt6333_regulator_driver);

MODULE_DESCRIPTION("MediaTek MT6333 companion PMIC regulator driver");
MODULE_LICENSE("GPL");
