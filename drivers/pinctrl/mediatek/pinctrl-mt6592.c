// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek MT6592 pinctrl / GPIO / EINT driver.
 * Register map and tables derived from MT6592 GPIO hardware specification.
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include "pinctrl-mtk-common.h"
#include "pinctrl-mtk-mt6592.h"

static const struct mtk_pin_spec_pupd_set_samereg mt6592_spec_pupd[] = {
	/* KPAD special pull-up/down (kpad_ctrl @ 0xda0, 0xdb0) */
	MTK_PIN_PUPD_SPEC_SR(74,  0xda0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(75,  0xdb0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(92,  0xda0,  6,  5,  4),
	MTK_PIN_PUPD_SPEC_SR(93,  0xda0, 10,  9,  8),
	MTK_PIN_PUPD_SPEC_SR(167, 0xdb0,  6,  5,  4),
	MTK_PIN_PUPD_SPEC_SR(168, 0xdb0, 10,  9,  8),

	/* MSDC1 special pull-up/down (msdc1_ctrl @ 0xc40..0xc80) */
	MTK_PIN_PUPD_SPEC_SR(124, 0xc50,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(125, 0xc40,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(126, 0xc70,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(127, 0xc70,  6,  5,  4),
	MTK_PIN_PUPD_SPEC_SR(128, 0xc70, 10,  9,  8),
	MTK_PIN_PUPD_SPEC_SR(129, 0xc70, 14, 13, 12),

	/* MSDC2 special pull-up/down (msdc2_ctrl @ 0xc90..0xcd0) */
	MTK_PIN_PUPD_SPEC_SR(114, 0xca0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(115, 0xc90,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(116, 0xcc0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(117, 0xcc0,  6,  5,  4),
	MTK_PIN_PUPD_SPEC_SR(118, 0xcc0, 10,  9,  8),
	MTK_PIN_PUPD_SPEC_SR(119, 0xcc0, 14, 13, 12),

	/* MSDC3 special pull-up/down (msdc3_ctrl @ 0xce0..0xd20) */
	MTK_PIN_PUPD_SPEC_SR(99,  0xcf0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(100, 0xce0,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(101, 0xd10,  2,  1,  0),
	MTK_PIN_PUPD_SPEC_SR(102, 0xd10,  6,  5,  4),
	MTK_PIN_PUPD_SPEC_SR(103, 0xd10, 10,  9,  8),
	MTK_PIN_PUPD_SPEC_SR(104, 0xd10, 14, 13, 12),
};

static const struct mtk_pin_ies_smt_set mt6592_ies_set[] = {
	MTK_PIN_IES_SMT_SPEC(0,   6,   0x900,  2),
	MTK_PIN_IES_SMT_SPEC(7,   10,  0x900,  3),
	MTK_PIN_IES_SMT_SPEC(11,  16,  0x900, 12),
	MTK_PIN_IES_SMT_SPEC(17,  20,  0x900, 13),
	MTK_PIN_IES_SMT_SPEC(21,  28,  0x900,  0),
	MTK_PIN_IES_SMT_SPEC(29,  38,  0x900,  1),
	MTK_PIN_IES_SMT_SPEC(39,  46,  0x900,  2),
	MTK_PIN_IES_SMT_SPEC(47,  49,  0x900,  4),
	MTK_PIN_IES_SMT_SPEC(50,  52,  0x900,  5),
	MTK_PIN_IES_SMT_SPEC(53,  56,  0x900,  6),
	MTK_PIN_IES_SMT_SPEC(57,  65,  0x900,  7),
	MTK_PIN_IES_SMT_SPEC(66,  71,  0x900,  8),
	MTK_PIN_IES_SMT_SPEC(72,  73,  0x900,  9),
	MTK_PIN_IES_SMT_SPEC(74,  75,  0x900, 10),
	MTK_PIN_IES_SMT_SPEC(76,  79,  0x900, 11),
	MTK_PIN_IES_SMT_SPEC(80,  83,  0x900, 14),
	MTK_PIN_IES_SMT_SPEC(84,  85,  0x900, 15),
	MTK_PIN_IES_SMT_SPEC(86,  87,  0x910,  0),
	MTK_PIN_IES_SMT_SPEC(88,  89,  0x910,  1),
	MTK_PIN_IES_SMT_SPEC(90,  91,  0x910,  2),
	MTK_PIN_IES_SMT_SPEC(92,  93,  0x900, 10),
	MTK_PIN_IES_SMT_SPEC(94,  98,  0x910,  2),
	MTK_PIN_IES_SMT_SPEC(99,  104, 0x910,  3),
	MTK_PIN_IES_SMT_SPEC(105, 107, 0x910,  4),
	MTK_PIN_IES_SMT_SPEC(108, 111, 0x910,  5),
	MTK_PIN_IES_SMT_SPEC(112, 113, 0x910,  6),
	MTK_PIN_IES_SMT_SPEC(120, 123, 0x910,  7),
	MTK_PIN_IES_SMT_SPEC(167, 168, 0x900, 10),
};

static const struct mtk_pin_ies_smt_set mt6592_smt_set[] = {
	MTK_PIN_IES_SMT_SPEC(0,   6,   0x920,  2),
	MTK_PIN_IES_SMT_SPEC(7,   10,  0x920,  3),
	MTK_PIN_IES_SMT_SPEC(11,  16,  0x920, 12),
	MTK_PIN_IES_SMT_SPEC(17,  20,  0x920, 13),
	MTK_PIN_IES_SMT_SPEC(21,  28,  0x920,  0),
	MTK_PIN_IES_SMT_SPEC(29,  38,  0x920,  1),
	MTK_PIN_IES_SMT_SPEC(39,  46,  0x920,  2),
	MTK_PIN_IES_SMT_SPEC(47,  49,  0x920,  4),
	MTK_PIN_IES_SMT_SPEC(50,  52,  0x920,  5),
	MTK_PIN_IES_SMT_SPEC(53,  56,  0x920,  6),
	MTK_PIN_IES_SMT_SPEC(57,  65,  0x920,  7),
	MTK_PIN_IES_SMT_SPEC(66,  71,  0x920,  8),
	MTK_PIN_IES_SMT_SPEC(72,  73,  0x920,  9),
	MTK_PIN_IES_SMT_SPEC(74,  75,  0x920, 10),
	MTK_PIN_IES_SMT_SPEC(76,  79,  0x920, 11),
	MTK_PIN_IES_SMT_SPEC(80,  83,  0x920, 14),
	MTK_PIN_IES_SMT_SPEC(84,  85,  0x920, 15),
	MTK_PIN_IES_SMT_SPEC(86,  87,  0x930,  0),
	MTK_PIN_IES_SMT_SPEC(88,  89,  0x930,  1),
	MTK_PIN_IES_SMT_SPEC(90,  91,  0x930,  2),
	MTK_PIN_IES_SMT_SPEC(92,  93,  0x920, 10),
	MTK_PIN_IES_SMT_SPEC(94,  98,  0x930,  2),
	MTK_PIN_IES_SMT_SPEC(99,  104, 0x930,  3),
	MTK_PIN_IES_SMT_SPEC(105, 107, 0x930,  4),
	MTK_PIN_IES_SMT_SPEC(108, 111, 0x930,  5),
	MTK_PIN_IES_SMT_SPEC(112, 113, 0x930,  6),
	MTK_PIN_IES_SMT_SPEC(120, 123, 0x930,  7),
	MTK_PIN_IES_SMT_SPEC(167, 168, 0x920, 10),
};

static const struct mtk_pinctrl_devdata mt6592_pinctrl_data = {
	.pins = mtk_pins_mt6592,
	.npins = ARRAY_SIZE(mtk_pins_mt6592),
	.spec_ies = mt6592_ies_set,
	.n_spec_ies = ARRAY_SIZE(mt6592_ies_set),
	.spec_pupd = mt6592_spec_pupd,
	.n_spec_pupd = ARRAY_SIZE(mt6592_spec_pupd),
	.spec_smt = mt6592_smt_set,
	.n_spec_smt = ARRAY_SIZE(mt6592_smt_set),
	.spec_pull_set = mtk_pctrl_spec_pull_set_samereg,
	.spec_ies_smt_set = mtk_pconf_spec_set_ies_smt_range,
	.dir_offset = 0x0000,
	.pullen_offset = 0x0100,
	.pullsel_offset = 0x0200,
	.dout_offset = 0x0400,
	.din_offset = 0x0500,
	.pinmux_offset = 0x0600,
	.type1_start = 169,
	.type1_end = 169,
	.port_shf = 4,
	.port_mask = 0xf,
	.port_align = 4,
	.mode_mask = 0xf,
	.mode_per_reg = 5,
	.mode_shf = 4,
	.eint_hw = {
		.port_mask = 7,
		.ports     = 6,
		.ap_num    = 169,
		.db_cnt    = 16,
		.db_time   = debounce_time_mt2701,
	},
};

static const struct of_device_id mt6592_pctrl_match[] = {
	{ .compatible = "mediatek,mt6592-pinctrl", .data = &mt6592_pinctrl_data },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6592_pctrl_match);

static struct platform_driver mtk_pinctrl_driver = {
	.probe = mtk_pctrl_common_probe,
	.driver = {
		.name = "mediatek-mt6592-pinctrl",
		.of_match_table = mt6592_pctrl_match,
	},
};

static int __init mtk_pinctrl_init(void)
{
	return platform_driver_register(&mtk_pinctrl_driver);
}
arch_initcall(mtk_pinctrl_init);

MODULE_DESCRIPTION("MediaTek MT6592 Pinctrl Driver");
MODULE_LICENSE("GPL v2");
MODULE_IMPORT_NS("MTK_PINCTRL");
