// SPDX-License-Identifier: MIT
#include "hwmon.h"

#include <array>
#include <cerrno>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

Fd::~Fd()
{
	if (fd_ >= 0)
		::close(fd_);
}

Fd::Fd(Fd &&other) noexcept : fd_(std::exchange(other.fd_, -1)) {}

Fd &Fd::operator=(Fd &&other) noexcept
{
	std::swap(fd_, other.fd_);
	return *this;
}

static Fd open_attr(const fs::path &path)
{
	const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		throw std::system_error(errno, std::generic_category(), path.string());
	return Fd(fd);
}

// Empty if the driver has no value to give (ENODATA) or the text is no number.
static std::optional<long> read_long(const Fd &fd)
{
	std::array<char, 32> buf{};
	const ssize_t n = ::pread(fd.get(), buf.data(), buf.size(), 0);

	if (n < 0 && errno != ENODATA)
		throw std::system_error(errno, std::generic_category(), "hwmon read");
	if (n <= 0)
		return std::nullopt;

	long value = 0;
	const auto [end, ec] = std::from_chars(buf.data(), buf.data() + n, value);
	if (ec != std::errc{} || end == buf.data())
		return std::nullopt;
	return value;
}

Guard Guard::find(const fs::path &class_dir, const std::string &name)
{
	for (const auto &entry : fs::directory_iterator(class_dir)) {
		std::ifstream file(entry.path() / "name");
		std::string found;
		if (std::getline(file, found) && found == name)
			return Guard(entry.path());
	}
	throw std::runtime_error("no hwmon device called " + name);
}

Guard::Guard(const fs::path &dir)
	: temp_(open_attr(dir / "temp1_input")),
	  alarm_(open_attr(dir / "temp1_max_alarm")),
	  fault_(open_attr(dir / "temp1_fault"))
{
}

GuardState Guard::read() const
{
	GuardState state;
	// Events first: a change after this point wakes poll() again.
	state.cutout = read_long(alarm_).value_or(1) != 0;
	state.fault = read_long(fault_).value_or(1) != 0;
	state.temp_mc = read_long(temp_);
	return state;
}

std::string to_json(const GuardState &state)
{
	std::string json = "{\"temp_c\":";

	if (state.temp_mc) {
		const long mc = *state.temp_mc;
		const long abs = mc < 0 ? -mc : mc;
		const std::string frac = std::to_string(abs % 1000);
		json += (mc < 0 ? "-" : "") + std::to_string(abs / 1000) + "." +
			std::string(3 - frac.size(), '0') + frac;
	} else {
		json += "null";
	}
	json += ",\"cutout\":";
	json += state.cutout ? "true" : "false";
	json += ",\"fault\":";
	json += state.fault ? "true" : "false";
	return json + "}";
}
