// SPDX-License-Identifier: MIT
#include "publisher.h"

#include <cstdio>
#include <stdexcept>
#include <utility>

#include <mosquitto.h>

namespace {
constexpr int kKeepaliveSeconds = 15;
constexpr int kQos = 1;

void check(int rc, const char *what)
{
	if (rc != MOSQ_ERR_SUCCESS)
		throw std::runtime_error(std::string(what) + ": " + mosquitto_strerror(rc));
}
} // namespace

void Publisher::Deleter::operator()(mosquitto *client) const noexcept
{
	mosquitto_destroy(client);
}

Publisher::Publisher(const std::string &host, int port, std::string prefix)
	: prefix_(std::move(prefix))
{
	mosquitto_lib_init();
	client_.reset(mosquitto_new(nullptr, true, this));
	if (!client_)
		throw std::runtime_error("mosquitto_new failed");

	const std::string status = prefix_ + "/status";
	check(mosquitto_will_set(client_.get(), status.c_str(), 7, "offline", kQos, true),
	      "will");
	mosquitto_connect_callback_set(client_.get(), on_connect);
	check(mosquitto_reconnect_delay_set(client_.get(), 1, 30, true), "reconnect delay");

	// The thread connects and reconnects, so a missing broker is no error here.
	const int rc = mosquitto_connect_async(client_.get(), host.c_str(), port,
					       kKeepaliveSeconds);
	if (rc != MOSQ_ERR_SUCCESS && rc != MOSQ_ERR_ERRNO)
		check(rc, "connect");
	check(mosquitto_loop_start(client_.get()), "loop");
}

Publisher::~Publisher()
{
	try {
		send(prefix_ + "/status", "offline");
	} catch (const std::exception &e) {
		std::fprintf(stderr, "%s\n", e.what());
	}
	mosquitto_disconnect(client_.get());
	mosquitto_loop_stop(client_.get(), false);
	client_.reset();
	mosquitto_lib_cleanup();
}

void Publisher::on_connect(mosquitto *, void *self, int rc)
{
	if (rc != 0) {
		std::fprintf(stderr, "broker refused: %s\n", mosquitto_connack_string(rc));
		return;
	}
	auto *publisher = static_cast<Publisher *>(self);
	const std::string topic = publisher->prefix_ + "/status";
	mosquitto_publish(publisher->client_.get(), nullptr, topic.c_str(), 6, "online",
			  kQos, true);
}

void Publisher::send(const std::string &topic, const std::string &payload)
{
	const int rc = mosquitto_publish(client_.get(), nullptr, topic.c_str(),
					 static_cast<int>(payload.size()), payload.data(),
					 kQos, true);
	// Without a connection the message is queued.
	if (rc != MOSQ_ERR_NO_CONN)
		check(rc, "publish");
}

void Publisher::publish_state(const std::string &json)
{
	send(prefix_ + "/state", json);
}
