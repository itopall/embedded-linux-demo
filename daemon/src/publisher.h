// SPDX-License-Identifier: MIT
#pragma once

#include <memory>
#include <string>

struct mosquitto;

// Retained MQTT messages on <prefix>/state, online or offline on <prefix>/status.
class Publisher {
public:
	Publisher(const std::string &host, int port, std::string prefix);
	~Publisher();
	Publisher(const Publisher &) = delete;
	Publisher &operator=(const Publisher &) = delete;

	// Kept by the library and sent after a reconnect if the broker is away.
	void publish_state(const std::string &json);

private:
	struct Deleter {
		void operator()(mosquitto *client) const noexcept;
	};

	static void on_connect(mosquitto *client, void *self, int rc);
	void send(const std::string &topic, const std::string &payload);

	std::string prefix_;
	std::unique_ptr<mosquitto, Deleter> client_;
};
