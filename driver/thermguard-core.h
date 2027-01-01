/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Thermal guard: register conversion and trip logic.
 *
 * Kept free of I/O so the same code runs in the driver and in the KUnit tests.
 */
#ifndef _THERMGUARD_CORE_H
#define _THERMGUARD_CORE_H

#include <linux/math.h>
#include <linux/minmax.h>
#include <linux/types.h>

#define THERMGUARD_TEMP_MIN	(-55000)
#define THERMGUARD_TEMP_MAX	125000

/* Consecutive failed reads before the guard trips. */
#define THERMGUARD_MAX_ERRORS	3

/**
 * struct thermguard_core - trip state
 * @max:	trip point, millidegrees Celsius
 * @max_hyst:	release point, millidegrees Celsius, always below @max
 * @errors:	consecutive failed reads
 * @fault:	the sensor is considered lost
 * @tripped:	the load must be cut off
 */
struct thermguard_core {
	int max;
	int max_hyst;
	unsigned int errors;
	bool fault;
	bool tripped;
};

/* 12 bit two's complement, left justified, 0.0625 degrees per step. */
static inline int thermguard_reg_to_mc(u16 reg)
{
	return ((s16)reg >> 4) * 625 / 10;
}

static inline u16 thermguard_mc_to_reg(int mc)
{
	mc = clamp(mc, THERMGUARD_TEMP_MIN, THERMGUARD_TEMP_MAX);

	return (u16)(DIV_ROUND_CLOSEST(mc * 10, 625) * 16);
}

static inline bool thermguard_limits_valid(int max, int max_hyst)
{
	return max <= THERMGUARD_TEMP_MAX && max_hyst >= THERMGUARD_TEMP_MIN &&
	       max_hyst < max;
}

/* A good reading. Inside the hysteresis band the previous decision stands. */
static inline void thermguard_core_sample(struct thermguard_core *core, int mc)
{
	core->errors = 0;
	core->fault = false;

	if (mc >= core->max)
		core->tripped = true;
	else if (mc <= core->max_hyst)
		core->tripped = false;
}

/* A failed reading. A guard that cannot see must cut the load off. */
static inline void thermguard_core_error(struct thermguard_core *core)
{
	if (core->errors < THERMGUARD_MAX_ERRORS)
		core->errors++;

	if (core->errors >= THERMGUARD_MAX_ERRORS) {
		core->fault = true;
		core->tripped = true;
	}
}

#endif /* _THERMGUARD_CORE_H */
