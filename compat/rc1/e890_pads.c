// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/mfd/syscon.h>
#include <linux/regmap.h>
#include <linux/of.h>
#define AGPIO_CFG 0x3c
#define EPHY_DIGITAL GENMASK(20,17)
static struct regmap *sysc;
static int __init pads_init(void)
{
    struct device_node *np;
    unsigned int val;
    np = of_find_compatible_node(NULL, NULL, "ebyte,e890");
    if (!np) return -ENODEV;
    of_node_put(np);
    sysc = syscon_regmap_lookup_by_compatible("ralink,mt7628-sysc");
    if (IS_ERR(sysc)) return PTR_ERR(sysc);
    if (regmap_read(sysc, AGPIO_CFG, &val) || val != 0x00e001ff) return -EINVAL;
    if (regmap_read(sysc, 0x60, &val) || (val & 15) != 5) return -EINVAL;
    return regmap_update_bits(sysc, AGPIO_CFG, EPHY_DIGITAL, EPHY_DIGITAL);
}
static void __exit pads_exit(void)
{
    regmap_update_bits(sysc, AGPIO_CFG, EPHY_DIGITAL, 0);
}
module_init(pads_init);
module_exit(pads_exit);
MODULE_LICENSE("GPL");
