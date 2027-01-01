// SPDX-License-Identifier: MIT
#include "hwmon.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

static int failures;

#define CHECK(expr) \
	do { \
		if (!(expr)) { \
			std::printf("%s:%d: %s\n", __FILE__, __LINE__, #expr); \
			failures++; \
		} \
	} while (0)

static void write(const fs::path &path, const char *text)
{
	std::ofstream(path) << text;
}

int main()
{
	std::string tmpl = (fs::temp_directory_path() / "hwmon-XXXXXX").string();
	const fs::path root = mkdtemp(tmpl.data());

	fs::create_directories(root / "hwmon0");
	fs::create_directories(root / "hwmon1");
	write(root / "hwmon0/name", "cpu_thermal\n");

	bool missing = false;
	try {
		Guard::find(root, "thermguard");
	} catch (const std::runtime_error &) {
		missing = true;
	}
	CHECK(missing);

	write(root / "hwmon1/name", "thermguard\n");
	write(root / "hwmon1/temp1_input", "-5062\n");
	write(root / "hwmon1/temp1_max_alarm", "0\n");
	write(root / "hwmon1/temp1_fault", "0\n");
	{
		const Guard guard = Guard::find(root, "thermguard");
		CHECK(to_json(guard.read()) ==
		      "{\"temp_c\":-5.062,\"cutout\":false,\"fault\":false}");

		// The same open files have to deliver new values.
		write(root / "hwmon1/temp1_input", "80000\n");
		write(root / "hwmon1/temp1_max_alarm", "1\n");
		CHECK(to_json(guard.read()) ==
		      "{\"temp_c\":80.000,\"cutout\":true,\"fault\":false}");

		// Unreadable values must not look like a healthy state.
		write(root / "hwmon1/temp1_input", "");
		write(root / "hwmon1/temp1_max_alarm", "");
		write(root / "hwmon1/temp1_fault", "x");
		CHECK(to_json(guard.read()) ==
		      "{\"temp_c\":null,\"cutout\":true,\"fault\":true}");
	}
	CHECK(to_json({-62, false, false}) ==
	      "{\"temp_c\":-0.062,\"cutout\":false,\"fault\":false}");

	fs::remove_all(root);
	std::printf(failures ? "%d failed\n" : "all passed\n", failures);
	return failures ? 1 : 0;
}
