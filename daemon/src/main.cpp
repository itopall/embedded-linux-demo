// SPDX-License-Identifier: MIT
//
// Reports the thermal guard over MQTT. The protection itself is in the kernel
// driver and does not depend on this program.
#include "hwmon.h"
#include "publisher.h"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <system_error>

#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

namespace {
struct Options {
	std::string host = "localhost";
	int port = 1883;
	std::string prefix = "thermguard";
	int period_s = 5;
};

Options parse(int argc, char **argv)
{
	Options options;
	int opt;

	while ((opt = ::getopt(argc, argv, "h:p:t:i:")) != -1) {
		switch (opt) {
		case 'h': options.host = optarg; break;
		case 'p': options.port = std::stoi(optarg); break;
		case 't': options.prefix = optarg; break;
		case 'i': options.period_s = std::stoi(optarg); break;
		default:
			std::fprintf(stderr,
				     "usage: %s [-h host] [-p port] [-t topic] [-i seconds]\n",
				     argv[0]);
			std::exit(2);
		}
	}
	if (options.port < 1 || options.port > 65535 || options.period_s < 1 ||
	    options.period_s > 3600)
		throw std::out_of_range("port or interval");
	return options;
}

// Blocked before any thread starts, so that only the signalfd sees them.
Fd block_signals()
{
	sigset_t mask;
	sigemptyset(&mask);
	sigaddset(&mask, SIGTERM);
	sigaddset(&mask, SIGINT);
	if (::sigprocmask(SIG_BLOCK, &mask, nullptr) < 0)
		throw std::system_error(errno, std::generic_category(), "sigprocmask");
	const int fd = ::signalfd(-1, &mask, SFD_CLOEXEC);
	if (fd < 0)
		throw std::system_error(errno, std::generic_category(), "signalfd");
	return Fd(fd);
}

int run(const Options &options)
{
	const Fd signals = block_signals();
	const Guard guard = Guard::find("/sys/class/hwmon", "thermguard");
	Publisher publisher(options.host, options.port, options.prefix);

	std::array<pollfd, 3> fds{{
		{signals.get(), POLLIN, 0},
		{guard.alarm_fd(), POLLPRI, 0},
		{guard.fault_fd(), POLLPRI, 0},
	}};

	while (true) {
		publisher.publish_state(to_json(guard.read()));

		const int n = ::poll(fds.data(), fds.size(), options.period_s * 1000);
		if (n < 0 && errno != EINTR)
			throw std::system_error(errno, std::generic_category(), "poll");
		if (n > 0 && fds[0].revents)
			return 0;
	}
}
} // namespace

int main(int argc, char **argv)
{
	try {
		return run(parse(argc, argv));
	} catch (const std::exception &e) {
		std::fprintf(stderr, "thermguardd: %s\n", e.what());
		return 1;
	}
}
