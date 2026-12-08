// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek MT6592 clock driver (apmixedsys, topckgen, infracfg, pericfg)
 * Derived from MT6592 downstream mt_clkmgr.h / mt_clkmgr.c
 */

#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#include "clk-gate.h"
#include "clk-mtk.h"
#include "clk-pll.h"

#include <dt-bindings/clock/mt6592-clk.h>

static DEFINE_SPINLOCK(mt6592_clk_lock);

/* ---------------- APMIXEDSYS (0x10209000) ---------------- */

#define MT6592_PLL_FMAX		(2000UL * MHZ)
#define CON0_MT6592_RST_BAR	BIT(24)

#define PLL(_id, _name, _reg, _pwr_reg, _en_mask, _flags, _pcwbits, _pd_reg, \
	    _pd_shift, _pcw_reg, _pcw_shift) {				\
		.id = _id,						\
		.name = _name,						\
		.reg = _reg,						\
		.pwr_reg = _pwr_reg,					\
		.en_mask = _en_mask,					\
		.flags = _flags,					\
		.rst_bar_mask = CON0_MT6592_RST_BAR,			\
		.fmax = MT6592_PLL_FMAX,				\
		.pcwbits = _pcwbits,					\
		.pd_reg = _pd_reg,					\
		.pd_shift = _pd_shift,					\
		.tuner_reg = 0,						\
		.pcw_reg = _pcw_reg,					\
		.pcw_shift = _pcw_shift,				\
	}

static const struct mtk_pll_data apmixed_plls[] = {
	PLL(CLK_APMIXED_ARMPLL, "armpll", 0x200, 0x20c, 0x80000000,
	    PLL_AO, 21, 0x204, 24, 0x204, 0),
	PLL(CLK_APMIXED_MAINPLL, "mainpll", 0x210, 0x21c, 0xf0000000,
	    PLL_AO | HAVE_RST_BAR, 21, 0x210, 4, 0x214, 0),
	PLL(CLK_APMIXED_UNIVPLL, "univpll", 0x220, 0x22c, 0xfc000000,
	    PLL_AO | HAVE_RST_BAR, 7, 0x220, 4, 0x224, 14),
	PLL(CLK_APMIXED_MMPLL, "mmpll", 0x230, 0x23c, 0x00000001,
	    0, 21, 0x230, 4, 0x234, 0),
	PLL(CLK_APMIXED_MSDCPLL, "msdcpll", 0x240, 0x24c, 0x00000001,
	    0, 21, 0x240, 4, 0x244, 0),
	PLL(CLK_APMIXED_VENCPLL, "vencpll", 0x250, 0x25c, 0x00000001,
	    0, 21, 0x250, 4, 0x254, 0),
	PLL(CLK_APMIXED_TVDPLL, "tvdpll", 0x260, 0x274, 0x00000001,
	    0, 21, 0x260, 4, 0x264, 0),
};

/* USB PHY 48MHz clock enable bit: UNIVPLL_CON0[26] (0x04000000) */
static const struct mtk_gate_regs univpll_con0_regs = {
	.set_ofs = 0x220,
	.clr_ofs = 0x220,
	.sta_ofs = 0x220,
};

static const struct mtk_gate apmixed_gates[] = {
	GATE_MTK(CLK_APMIXED_UNIVPLL_USB48M, "univpll_usb48m", "univpll",
		 &univpll_con0_regs, 26, &mtk_clk_gate_ops_no_setclr_inv),
};

static int clk_mt6592_apmixed_probe(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *clk_data;
	struct device_node *node = pdev->dev.of_node;
	int ret;

	clk_data = mtk_alloc_clk_data(CLK_APMIXED_NR);
	if (!clk_data)
		return -ENOMEM;

	ret = mtk_clk_register_plls(&pdev->dev, apmixed_plls,
				    ARRAY_SIZE(apmixed_plls), clk_data);
	if (ret)
		goto free_clk_data;

	ret = mtk_clk_register_gates(&pdev->dev, node, apmixed_gates,
				     ARRAY_SIZE(apmixed_gates), clk_data);
	if (ret)
		goto unregister_plls;

	ret = of_clk_add_hw_provider(node, of_clk_hw_onecell_get, clk_data);
	if (ret)
		goto unregister_gates;

	platform_set_drvdata(pdev, clk_data);

	return 0;

unregister_gates:
	mtk_clk_unregister_gates(apmixed_gates, ARRAY_SIZE(apmixed_gates),
				 clk_data);
unregister_plls:
	mtk_clk_unregister_plls(apmixed_plls, ARRAY_SIZE(apmixed_plls),
				clk_data);
free_clk_data:
	mtk_free_clk_data(clk_data);

	return ret;
}

static void clk_mt6592_apmixed_remove(struct platform_device *pdev)
{
	struct device_node *node = pdev->dev.of_node;
	struct clk_hw_onecell_data *clk_data = platform_get_drvdata(pdev);

	of_clk_del_provider(node);
	mtk_clk_unregister_gates(apmixed_gates, ARRAY_SIZE(apmixed_gates),
				 clk_data);
	mtk_clk_unregister_plls(apmixed_plls, ARRAY_SIZE(apmixed_plls),
				clk_data);
	mtk_free_clk_data(clk_data);
}

/* ---------------- TOPCKGEN (0x10000000) ---------------- */

static const struct mtk_fixed_factor top_fixed_divs[] = {
	FACTOR(CLK_TOP_SYSPLL_D2, "syspll_d2", "mainpll", 1, 2),
	FACTOR(CLK_TOP_SYSPLL_D3, "syspll_d3", "mainpll", 1, 3),
	FACTOR(CLK_TOP_SYSPLL_D5, "syspll_d5", "mainpll", 1, 5),
	FACTOR(CLK_TOP_SYSPLL_D7, "syspll_d7", "mainpll", 1, 7),
	FACTOR(CLK_TOP_SYSPLL1_D2, "syspll1_d2", "syspll_d2", 1, 2),
	FACTOR(CLK_TOP_SYSPLL1_D4, "syspll1_d4", "syspll_d2", 1, 4),
	FACTOR(CLK_TOP_SYSPLL1_D8, "syspll1_d8", "syspll_d2", 1, 8),
	FACTOR(CLK_TOP_SYSPLL1_D16, "syspll1_d16", "syspll_d2", 1, 16),
	FACTOR(CLK_TOP_SYSPLL2_D2, "syspll2_d2", "syspll_d3", 1, 2),
	FACTOR(CLK_TOP_SYSPLL2_D4, "syspll2_d4", "syspll_d3", 1, 4),
	FACTOR(CLK_TOP_SYSPLL2_D8, "syspll2_d8", "syspll_d3", 1, 8),
	FACTOR(CLK_TOP_SYSPLL3_D2, "syspll3_d2", "syspll_d5", 1, 2),
	FACTOR(CLK_TOP_SYSPLL3_D4, "syspll3_d4", "syspll_d5", 1, 4),
	FACTOR(CLK_TOP_SYSPLL4_D2, "syspll4_d2", "syspll_d7", 1, 2),
	FACTOR(CLK_TOP_SYSPLL4_D4, "syspll4_d4", "syspll_d7", 1, 4),

	FACTOR(CLK_TOP_UNIVPLL_D2, "univpll_d2", "univpll", 1, 2),
	FACTOR(CLK_TOP_UNIVPLL_D3, "univpll_d3", "univpll", 1, 3),
	FACTOR(CLK_TOP_UNIVPLL_D5, "univpll_d5", "univpll", 1, 5),
	FACTOR(CLK_TOP_UNIVPLL_D7, "univpll_d7", "univpll", 1, 7),
	FACTOR(CLK_TOP_UNIVPLL_D26, "univpll_d26", "univpll", 1, 26),
	FACTOR(CLK_TOP_UNIVPLL1_D2, "univpll1_d2", "univpll_d2", 1, 2),
	FACTOR(CLK_TOP_UNIVPLL1_D4, "univpll1_d4", "univpll_d2", 1, 4),
	FACTOR(CLK_TOP_UNIVPLL1_D8, "univpll1_d8", "univpll_d2", 1, 8),
	FACTOR(CLK_TOP_UNIVPLL2_D2, "univpll2_d2", "univpll_d3", 1, 2),
	FACTOR(CLK_TOP_UNIVPLL2_D4, "univpll2_d4", "univpll_d3", 1, 4),
	FACTOR(CLK_TOP_UNIVPLL2_D8, "univpll2_d8", "univpll_d3", 1, 8),
	FACTOR(CLK_TOP_UNIVPLL3_D2, "univpll3_d2", "univpll_d5", 1, 2),
	FACTOR(CLK_TOP_UNIVPLL3_D4, "univpll3_d4", "univpll_d5", 1, 4),
	FACTOR(CLK_TOP_UNIVPLL3_D8, "univpll3_d8", "univpll_d5", 1, 8),

	FACTOR(CLK_TOP_MSDCPLL_D2, "msdcpll_d2", "msdcpll", 1, 2),
	FACTOR(CLK_TOP_MSDCPLL_D4, "msdcpll_d4", "msdcpll", 1, 4),
	FACTOR(CLK_TOP_MMPLL_D2, "mmpll_d2", "mmpll", 1, 2),
	FACTOR(CLK_TOP_AXISEL_D4, "axisel_d4", "axi_sel", 1, 4),
};

static const char * const axi_parents[] = {
	"clk26m", "syspll1_d2", "syspll_d5", "syspll1_d4",
	"univpll_d5", "univpll2_d2", "mmpll_d2", "clk26m",
};

static const char * const mm_parents[] = {
	"clk26m", "vencpll", "syspll1_d2", "syspll_d5",
	"syspll1_d4", "univpll_d5", "univpll2_d2", "mmpll_d2",
};

static const char * const pwm_parents[] = {
	"clk26m", "univpll2_d4", "univpll3_d2", "univpll1_d4",
};

static const char * const vdec_parents[] = {
	"clk26m", "syspll1_d2", "syspll_d5", "syspll1_d4",
	"univpll_d5", "univpll2_d2", "mmpll_d2", "clk26m",
};

static const char * const mfg_parents[] = {
	"clk26m", "mmpll", "clk26m", "clk26m",
	"univpll_d3", "syspll1_d2", "syspll_d5", "univpll1_d2",
};

static const char * const camtg_parents[] = {
	"clk26m", "univpll_d26", "univpll2_d2", "syspll3_d2",
	"syspll3_d4", "msdcpll_d2", "mmpll_d2",
};

static const char * const uart_parents[] = {
	"clk26m", "univpll2_d8",
};

static const char * const spi_parents[] = {
	"clk26m", "syspll3_d2", "syspll4_d2", "univpll2_d4", "univpll1_d8",
};

static const char * const usb20_parents[] = {
	"clk26m", "univpll1_d8", "univpll3_d4",
};

static const char * const msdc30_parents[] = {
	"clk26m", "msdcpll_d2", "syspll2_d2", "syspll1_d4",
	"univpll1_d4", "univpll2_d4", "syspll2_d4", "msdcpll_d4",
};

static const char * const audio_parents[] = {
	"clk26m", "syspll1_d16",
};

static const char * const aud_intbus_parents[] = {
	"clk26m", "syspll1_d4", "syspll4_d2", "univpll3_d2", "univpll2_d4",
};

static const struct mtk_composite top_muxes[] = {
	/* CLK_CFG_0 (0x0040) */
	MUX_GATE_FLAGS(CLK_TOP_AXI_SEL, "axi_sel", axi_parents,
		       0x0040, 0, 3, 7, CLK_IS_CRITICAL),
	MUX_GATE(CLK_TOP_MM_SEL, "mm_sel", mm_parents,
		 0x0040, 24, 3, 31),
	/* CLK_CFG_1 (0x0050) */
	MUX_GATE(CLK_TOP_PWM_SEL, "pwm_sel", pwm_parents,
		 0x0050, 0, 2, 7),
	MUX_GATE(CLK_TOP_VDEC_SEL, "vdec_sel", vdec_parents,
		 0x0050, 8, 3, 15),
	MUX_GATE_FLAGS(CLK_TOP_MFG_SEL, "mfg_sel", mfg_parents,
		       0x0050, 16, 3, 23, 0),
	MUX_GATE(CLK_TOP_CAMTG_SEL, "camtg_sel", camtg_parents,
		 0x0050, 24, 3, 31),
	/* CLK_CFG_2 (0x0060) */
	MUX_GATE(CLK_TOP_UART_SEL, "uart_sel", uart_parents,
		 0x0060, 0, 1, 7),
	MUX_GATE(CLK_TOP_SPI0_SEL, "spi0_sel", spi_parents,
		 0x0060, 8, 3, 15),
	MUX_GATE(CLK_TOP_USB20_SEL, "usb20_sel", usb20_parents,
		 0x0060, 16, 2, 23),
	MUX_GATE(CLK_TOP_MSDC30_0_SEL, "msdc30_0_sel", msdc30_parents,
		 0x0060, 24, 3, 31),
	/* CLK_CFG_3 (0x0070) */
	MUX_GATE(CLK_TOP_MSDC30_1_SEL, "msdc30_1_sel", msdc30_parents,
		 0x0070, 0, 3, 7),
	MUX_GATE(CLK_TOP_MSDC30_2_SEL, "msdc30_2_sel", msdc30_parents,
		 0x0070, 8, 3, 15),
	MUX_GATE(CLK_TOP_AUDIO_SEL, "audio_sel", audio_parents,
		 0x0070, 16, 1, 23),
	MUX_GATE(CLK_TOP_AUDINTBUS_SEL, "aud_intbus_sel", aud_intbus_parents,
		 0x0070, 24, 3, 31),
	/* CLK_CFG_4 (0x0080) */
	MUX_GATE(CLK_TOP_MSDC30_3_SEL, "msdc30_3_sel", msdc30_parents,
		 0x0080, 16, 3, 23),
};

static const struct mtk_clk_desc topck_desc = {
	.factor_clks = top_fixed_divs,
	.num_factor_clks = ARRAY_SIZE(top_fixed_divs),
	.composite_clks = top_muxes,
	.num_composite_clks = ARRAY_SIZE(top_muxes),
	.clk_lock = &mt6592_clk_lock,
	.shared_io = true,
};

/* ---------------- INFRACFG (0x10001000) ---------------- */

static const struct mtk_gate_regs infra_cg_regs = {
	.set_ofs = 0x0040,
	.clr_ofs = 0x0044,
	.sta_ofs = 0x0048,
};

#define GATE_INFRA(_id, _name, _parent, _shift) \
	GATE_MTK(_id, _name, _parent, &infra_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

static const struct mtk_gate infra_clks[] = {
	GATE_INFRA(CLK_INFRA_DBGCLK, "infra_dbgclk", "axi_sel", 0),
	GATE_MTK_FLAGS(CLK_INFRA_SMI, "infra_smi", "mm_sel", &infra_cg_regs,
		       1, &mtk_clk_gate_ops_setclr, CLK_IS_CRITICAL),
	GATE_INFRA(CLK_INFRA_AUDIO, "infra_audio", "aud_intbus_sel", 5),
	GATE_INFRA(CLK_INFRA_EFUSE, "infra_efuse", "clk26m", 6),
	GATE_INFRA(CLK_INFRA_L2C_SRAM, "infra_l2c_sram", "axi_sel", 7),
	GATE_INFRA(CLK_INFRA_M4U, "infra_m4u", "axi_sel", 8),
	GATE_INFRA(CLK_INFRA_CONNMCU, "infra_connmcu", "axi_sel", 12),
	GATE_INFRA(CLK_INFRA_TRNG, "infra_trng", "axi_sel", 13),
	GATE_INFRA(CLK_INFRA_CPUM, "infra_cpum", "axi_sel", 15),
	GATE_INFRA(CLK_INFRA_KP, "infra_kp", "axi_sel", 16),
	GATE_INFRA(CLK_INFRA_CCIF0, "infra_ccif0", "axi_sel", 20),
	GATE_INFRA(CLK_INFRA_PMICWRAP, "infra_pmicwrap", "axi_sel", 23),
};

static const char * const cpu_parents[] = {
	"clk26m", "armpll", "mainpll", "univpll",
};

static const struct mtk_composite infra_muxes[] = {
	MUX_FLAGS(CLK_INFRA_CPUSEL, "infra_cpu_sel", cpu_parents,
		  0x0000, 2, 2, CLK_SET_RATE_PARENT | CLK_IS_CRITICAL),
};

static u16 infrasys_rst_ofs[] = { 0x30, 0x34 };

static const struct mtk_clk_rst_desc infra_rst_desc = {
	.version = MTK_RST_SIMPLE,
	.rst_bank_ofs = infrasys_rst_ofs,
	.rst_bank_nr = ARRAY_SIZE(infrasys_rst_ofs),
};

static const struct mtk_clk_desc infra_desc = {
	.clks = infra_clks,
	.num_clks = ARRAY_SIZE(infra_clks),
	.composite_clks = infra_muxes,
	.num_composite_clks = ARRAY_SIZE(infra_muxes),
	.rst_desc = &infra_rst_desc,
	.clk_lock = &mt6592_clk_lock,
	.shared_io = true,
};

/* ---------------- PERICFG (0x10003000) ---------------- */

static const struct mtk_gate_regs peri0_cg_regs = {
	.set_ofs = 0x0008,
	.clr_ofs = 0x0010,
	.sta_ofs = 0x0018,
};

#define GATE_PERI(_id, _name, _parent, _shift) \
	GATE_MTK(_id, _name, _parent, &peri0_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

static const struct mtk_gate peri_clks[] = {
	GATE_PERI(CLK_PERI_NFI, "peri_nfi", "axi_sel", 0),
	GATE_PERI(CLK_PERI_THERM, "peri_therm", "axi_sel", 1),
	GATE_PERI(CLK_PERI_PWM1, "peri_pwm1", "pwm_sel", 2),
	GATE_PERI(CLK_PERI_PWM2, "peri_pwm2", "pwm_sel", 3),
	GATE_PERI(CLK_PERI_PWM3, "peri_pwm3", "pwm_sel", 4),
	GATE_PERI(CLK_PERI_PWM4, "peri_pwm4", "pwm_sel", 5),
	GATE_PERI(CLK_PERI_PWM5, "peri_pwm5", "pwm_sel", 6),
	GATE_PERI(CLK_PERI_PWM6, "peri_pwm6", "pwm_sel", 7),
	GATE_PERI(CLK_PERI_PWM7, "peri_pwm7", "pwm_sel", 8),
	GATE_PERI(CLK_PERI_PWM, "peri_pwm", "pwm_sel", 9),
	GATE_PERI(CLK_PERI_USB0, "peri_usb0", "usb20_sel", 10),
	GATE_PERI(CLK_PERI_AP_DMA, "peri_ap_dma", "axi_sel", 11),
	GATE_PERI(CLK_PERI_MSDC30_0, "peri_msdc30_0", "msdc30_0_sel", 12),
	GATE_PERI(CLK_PERI_MSDC30_1, "peri_msdc30_1", "msdc30_1_sel", 13),
	GATE_PERI(CLK_PERI_MSDC30_2, "peri_msdc30_2", "msdc30_2_sel", 14),
	GATE_PERI(CLK_PERI_NLI, "peri_nli", "axi_sel", 15),
	GATE_PERI(CLK_PERI_UART0, "peri_uart0", "uart_sel", 16),
	GATE_PERI(CLK_PERI_UART1, "peri_uart1", "uart_sel", 17),
	GATE_PERI(CLK_PERI_UART2, "peri_uart2", "uart_sel", 18),
	GATE_PERI(CLK_PERI_UART3, "peri_uart3", "uart_sel", 19),
	GATE_PERI(CLK_PERI_BTIF, "peri_btif", "axi_sel", 20),
	GATE_PERI(CLK_PERI_I2C0, "peri_i2c0", "axi_sel", 21),
	GATE_PERI(CLK_PERI_I2C1, "peri_i2c1", "axi_sel", 22),
	GATE_PERI(CLK_PERI_I2C2, "peri_i2c2", "axi_sel", 23),
	GATE_PERI(CLK_PERI_AUXADC, "peri_auxadc", "clk26m", 24),
	GATE_PERI(CLK_PERI_SPI0, "peri_spi0", "spi0_sel", 25),
	GATE_PERI(CLK_PERI_MSDC30_3, "peri_msdc30_3", "msdc30_3_sel", 26),
};

static u16 pericfg_rst_ofs[] = { 0x0, 0x4 };

static const struct mtk_clk_rst_desc peri_rst_desc = {
	.version = MTK_RST_SIMPLE,
	.rst_bank_ofs = pericfg_rst_ofs,
	.rst_bank_nr = ARRAY_SIZE(pericfg_rst_ofs),
};

static const struct mtk_clk_desc peri_desc = {
	.clks = peri_clks,
	.num_clks = ARRAY_SIZE(peri_clks),
	.rst_desc = &peri_rst_desc,
};

/* ---------------- G3DSYS / MFG (0x13000000) ---------------- */

static const struct mtk_gate_regs g3d_cg_regs = {
	.sta_ofs = 0x0000,
	.set_ofs = 0x0004,
	.clr_ofs = 0x0008,
};

#define GATE_G3D(_id, _name, _parent, _shift) \
	GATE_MTK_FLAGS(_id, _name, _parent, &g3d_cg_regs, _shift, \
		       &mtk_clk_gate_ops_setclr, CLK_SET_RATE_PARENT)

static const struct mtk_gate g3d_clks[] = {
	GATE_G3D(CLK_MFG_G3D, "mfg_g3d", "mfg_sel", 0),
};

static u16 g3d_rst_ofs[] = { 0x000c };

static const struct mtk_clk_rst_desc g3d_rst_desc = {
	.version = MTK_RST_SIMPLE,
	.rst_bank_ofs = g3d_rst_ofs,
	.rst_bank_nr = ARRAY_SIZE(g3d_rst_ofs),
};

static const struct mtk_clk_desc g3d_desc = {
	.clks = g3d_clks,
	.num_clks = ARRAY_SIZE(g3d_clks),
	.rst_desc = &g3d_rst_desc,
	.need_runtime_pm = true,
};

/* ---------------- MMSYS (0x14000000) ---------------- */

static const struct mtk_gate_regs mm0_cg_regs = {
	.sta_ofs = 0x0100,
	.set_ofs = 0x0104,
	.clr_ofs = 0x0108,
};

static const struct mtk_gate_regs mm1_cg_regs = {
	.sta_ofs = 0x0110,
	.set_ofs = 0x0114,
	.clr_ofs = 0x0118,
};

#define GATE_MM0(_id, _name, _parent, _shift) \
	GATE_MTK(_id, _name, _parent, &mm0_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

#define GATE_MM1(_id, _name, _parent, _shift) \
	GATE_MTK(_id, _name, _parent, &mm1_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

static const struct mtk_gate mm_clks[] = {
	GATE_MTK_FLAGS(CLK_MM_SMI_COMMON, "mm_smi_comm", "mm_sel", &mm0_cg_regs,
		       0, &mtk_clk_gate_ops_setclr, CLK_IS_CRITICAL),
	GATE_MTK_FLAGS(CLK_MM_SMI_LARB0, "mm_smi_larb0", "mm_sel", &mm0_cg_regs,
		       1, &mtk_clk_gate_ops_setclr, CLK_IS_CRITICAL),
	GATE_MM0(CLK_MM_CMDQ, "mm_cmdq", "mm_sel", 2),
	GATE_MTK_FLAGS(CLK_MM_MUTEX, "mm_mutex", "mm_sel", &mm0_cg_regs,
		       3, &mtk_clk_gate_ops_setclr, CLK_IS_CRITICAL),
	GATE_MM0(CLK_MM_DISP_COLOR, "mm_disp_color", "mm_sel", 4),
	GATE_MM0(CLK_MM_DISP_BLS, "mm_disp_bls", "mm_sel", 5),
	GATE_MM0(CLK_MM_DISP_WDMA, "mm_disp_wdma", "mm_sel", 6),
	GATE_MM0(CLK_MM_DISP_RDMA, "mm_disp_rdma", "mm_sel", 7),
	GATE_MM0(CLK_MM_DISP_OVL, "mm_disp_ovl", "mm_sel", 8),
	GATE_MM0(CLK_MM_MDP_TDSHP, "mm_mdp_tdshp", "mm_sel", 9),
	GATE_MM0(CLK_MM_MDP_WROT, "mm_mdp_wrot", "mm_sel", 10),
	GATE_MM0(CLK_MM_MDP_WDMA, "mm_mdp_wdma", "mm_sel", 11),
	GATE_MM0(CLK_MM_MDP_RSZ1, "mm_mdp_rsz1", "mm_sel", 12),
	GATE_MM0(CLK_MM_MDP_RSZ0, "mm_mdp_rsz0", "mm_sel", 13),
	GATE_MM0(CLK_MM_MDP_RDMA, "mm_mdp_rdma", "mm_sel", 14),
	GATE_MM0(CLK_MM_MDP_BLS_26M, "mm_mdp_bls_26m", "pwm_sel", 15),
	GATE_MM0(CLK_MM_CAM_MDP, "mm_cam_mdp", "mm_sel", 16),
	GATE_MM0(CLK_MM_FAKE_ENG, "mm_fake_eng", "mm_sel", 17),
	GATE_MM0(CLK_MM_MUTEX_32K, "mm_mutex_32k", "rtc32k", 18),
	GATE_MM0(CLK_MM_DISP_RDMA1, "mm_disp_rdma1", "mm_sel", 19),
	GATE_MM0(CLK_MM_DISP_UFOE, "mm_disp_ufoe", "mm_sel", 20),
	GATE_MM1(CLK_MM_DSI_ENGINE, "mm_dsi_eng", "mm_sel", 0),
	GATE_MM1(CLK_MM_DSI_DIG, "mm_dsi_dig", "mm_sel", 1),
	GATE_MM1(CLK_MM_DPI_DIGL, "mm_dpi_digl", "mm_sel", 2),
	GATE_MM1(CLK_MM_DPI_ENGINE, "mm_dpi_eng", "mm_sel", 3),
};

static const struct mtk_clk_desc mm_desc = {
	.clks = mm_clks,
	.num_clks = ARRAY_SIZE(mm_clks),
};

static const struct platform_device_id clk_mt6592_mm_id_table[] = {
	{ .name = "clk-mt6592-mm", .driver_data = (kernel_ulong_t)&mm_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(platform, clk_mt6592_mm_id_table);

static const struct of_device_id of_match_clk_mt6592_apmixed[] = {
	{ .compatible = "mediatek,mt6592-apmixedsys" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6592_apmixed);

static const struct of_device_id of_match_clk_mt6592[] = {
	{ .compatible = "mediatek,mt6592-topckgen", .data = &topck_desc },
	{ .compatible = "mediatek,mt6592-infracfg", .data = &infra_desc },
	{ .compatible = "mediatek,mt6592-pericfg",  .data = &peri_desc },
	{ .compatible = "mediatek,mt6592-g3dsys",   .data = &g3d_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6592);

static struct platform_driver clk_mt6592_apmixed_drv = {
	.probe = clk_mt6592_apmixed_probe,
	.remove = clk_mt6592_apmixed_remove,
	.driver = {
		.name = "clk-mt6592-apmixed",
		.of_match_table = of_match_clk_mt6592_apmixed,
	},
};

static struct platform_driver clk_mt6592_drv = {
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
	.driver = {
		.name = "clk-mt6592",
		.of_match_table = of_match_clk_mt6592,
	},
};

static struct platform_driver clk_mt6592_mm_drv = {
	.probe = mtk_clk_pdev_probe,
	.remove = mtk_clk_pdev_remove,
	.driver = {
		.name = "clk-mt6592-mm",
	},
	.id_table = clk_mt6592_mm_id_table,
};

static struct platform_driver * const clk_mt6592_drivers[] = {
	&clk_mt6592_apmixed_drv,
	&clk_mt6592_drv,
	&clk_mt6592_mm_drv,
};

static int __init clk_mt6592_init(void)
{
	return platform_register_drivers(clk_mt6592_drivers,
					 ARRAY_SIZE(clk_mt6592_drivers));
}
arch_initcall(clk_mt6592_init);

static void __exit clk_mt6592_exit(void)
{
	platform_unregister_drivers(clk_mt6592_drivers,
				      ARRAY_SIZE(clk_mt6592_drivers));
}
module_exit(clk_mt6592_exit);

MODULE_DESCRIPTION("MediaTek MT6592 clock driver");
MODULE_LICENSE("GPL");
