// SPDX-License-Identifier: GPL-2.0-only
/* KUnit tests for the conversion and the trip logic. */

#include <kunit/test.h>
#include <linux/module.h>

#include "thermguard-core.h"

static void thermguard_test_reg_to_mc(struct kunit *test)
{
	/* Values from the TMP105 data sheet, table "Temperature Data Format". */
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0x7ff0), 127937);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0x6400), 100000);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0x1900), 25000);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0x0040), 250);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0x0000), 0);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0xffc0), -250);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0xe700), -25000);
	KUNIT_EXPECT_EQ(test, thermguard_reg_to_mc(0xc900), -55000);
}

static void thermguard_test_mc_to_reg(struct kunit *test)
{
	int mc;

	KUNIT_EXPECT_EQ(test, thermguard_mc_to_reg(80000), 0x5000);
	KUNIT_EXPECT_EQ(test, thermguard_mc_to_reg(-25000), 0xe700);
	/* Out of range values are clamped and must not wrap. */
	KUNIT_EXPECT_EQ(test, thermguard_mc_to_reg(INT_MAX), 0x7d00);
	KUNIT_EXPECT_EQ(test, thermguard_mc_to_reg(INT_MIN), 0xc900);

	for (mc = THERMGUARD_TEMP_MIN; mc <= THERMGUARD_TEMP_MAX; mc += 7) {
		int back = thermguard_reg_to_mc(thermguard_mc_to_reg(mc));

		if (abs(back - mc) > 32)
			KUNIT_FAIL(test, "%d became %d", mc, back);
	}
}

static void thermguard_test_limits(struct kunit *test)
{
	KUNIT_EXPECT_TRUE(test, thermguard_limits_valid(80000, 75000));
	KUNIT_EXPECT_FALSE(test, thermguard_limits_valid(75000, 75000));
	KUNIT_EXPECT_FALSE(test, thermguard_limits_valid(70000, 75000));
	KUNIT_EXPECT_FALSE(test, thermguard_limits_valid(125001, 75000));
	KUNIT_EXPECT_FALSE(test, thermguard_limits_valid(0, -55001));
}

static void thermguard_test_hysteresis(struct kunit *test)
{
	struct thermguard_core core = { .max = 80000, .max_hyst = 75000 };

	thermguard_core_sample(&core, 79999);
	KUNIT_EXPECT_FALSE(test, core.tripped);
	thermguard_core_sample(&core, 80000);
	KUNIT_EXPECT_TRUE(test, core.tripped);
	thermguard_core_sample(&core, 75001);
	KUNIT_EXPECT_TRUE(test, core.tripped);
	thermguard_core_sample(&core, 75000);
	KUNIT_EXPECT_FALSE(test, core.tripped);
	thermguard_core_sample(&core, 79999);
	KUNIT_EXPECT_FALSE(test, core.tripped);
}

static void thermguard_test_sensor_loss(struct kunit *test)
{
	struct thermguard_core core = { .max = 80000, .max_hyst = 75000 };
	int i;

	/* Single errors are tolerated, a good sample starts the count again. */
	for (i = 0; i < 10; i++) {
		thermguard_core_error(&core);
		thermguard_core_error(&core);
		KUNIT_EXPECT_FALSE(test, core.fault);
		KUNIT_EXPECT_FALSE(test, core.tripped);
		thermguard_core_sample(&core, 25000);
	}

	for (i = 0; i < THERMGUARD_MAX_ERRORS; i++)
		thermguard_core_error(&core);
	KUNIT_EXPECT_TRUE(test, core.fault);
	KUNIT_EXPECT_TRUE(test, core.tripped);

	/* Back, but still warm: the fault ends, the load stays off. */
	thermguard_core_sample(&core, 78000);
	KUNIT_EXPECT_FALSE(test, core.fault);
	KUNIT_EXPECT_TRUE(test, core.tripped);
	thermguard_core_sample(&core, 70000);
	KUNIT_EXPECT_FALSE(test, core.tripped);
}

static struct kunit_case thermguard_test_cases[] = {
	KUNIT_CASE(thermguard_test_reg_to_mc),
	KUNIT_CASE(thermguard_test_mc_to_reg),
	KUNIT_CASE(thermguard_test_limits),
	KUNIT_CASE(thermguard_test_hysteresis),
	KUNIT_CASE(thermguard_test_sensor_loss),
	{ }
};

static struct kunit_suite thermguard_test_suite = {
	.name = "thermguard",
	.test_cases = thermguard_test_cases,
};

kunit_test_suite(thermguard_test_suite);

MODULE_DESCRIPTION("KUnit tests for the thermal guard");
MODULE_LICENSE("GPL");
