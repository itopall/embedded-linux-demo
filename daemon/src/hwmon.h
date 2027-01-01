// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <optional>
#include <string>

// An open file descriptor that closes itself.
class Fd {
public:
	explicit Fd(int fd = -1) noexcept : fd_(fd) {}
	~Fd();
	Fd(Fd &&other) noexcept;
	Fd &operator=(Fd &&other) noexcept;
	Fd(const Fd &) = delete;
	Fd &operator=(const Fd &) = delete;

	int get() const noexcept { return fd_; }

private:
	int fd_;
};

struct GuardState {
	std::optional<long> temp_mc; // empty while the sensor gives no reading
	bool cutout = true;
	bool fault = false;
};

// The sysfs files of one thermal guard.
class Guard {
public:
	// Searches class_dir for the device called name. Throws if it is missing.
	static Guard find(const std::filesystem::path &class_dir, const std::string &name);

	explicit Guard(const std::filesystem::path &dir);

	// Reading also rearms poll() on the event files.
	GuardState read() const;

	// The kernel signals POLLPRI on these when their value changes.
	int alarm_fd() const noexcept { return alarm_.get(); }
	int fault_fd() const noexcept { return fault_.get(); }

private:
	Fd temp_;
	Fd alarm_;
	Fd fault_;
};

std::string to_json(const GuardState &state);
