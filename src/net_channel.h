#pragma once

#include <functional>

#include "net_codec.h"

// Messages between two sides that know each other, over packets that may get lost, come twice or in another order.
//
// Each packet has all reliable messages that the other side didn't confirm yet, the oldest first, as many as fit. So
// nothing has to wait for a timer when a packet is lost, and they arrive once and in their order. There are few of them.
// The others are sent once.
struct NetChannel {
	uint64_t session; // both sides know it and nobody else, packets without it are ignored

	struct Message {
		uint32_t id;
		mu::Vec<uint8_t> bytes; // kind, u16 size, content
	};
	mu::Vec<Message> unconfirmed;
	uint32_t last_id_out, last_id_in; // of reliable messages, from 1
	mu::Vec<uint8_t> unreliable; // messages for the next packets, one after the other
	bool has_news;       // something was pushed since the last packet
	bool overflowed;     // the other side didn't confirm anything for too long, give it up

	uint32_t last_packet_out, last_packet_in;
	double last_sent;    // seconds of NetChannel's `now`
	double last_heard;
	double peer_time;    // the clock of the other side, when it sent the last packet
	double peer_sim_time; // same, World::sim.time
	float round_trip = -1; // seconds, smoothed, -1 if unknown
	int malformed;       // messages that made no sense
};

constexpr size_t NET_UNCONFIRMED_MAX = 4096; // messages
constexpr size_t NET_UNRELIABLE_MAX = 64 * 1024; // bytes

void net_channel_push(NetChannel& self, NetMessage kind, const mu::Vec<uint8_t>& content, bool reliable);

template<typename T>
void net_channel_send(NetChannel& self, NetMessage kind, const T& message, bool reliable = true) {
	mu::Vec<uint8_t> content(mu::memory::tmp());
	auto stream = net_stream_writer(content);
	net_sync(stream, const_cast<T&>(message)); // only reads it
	net_channel_push(self, kind, content, reliable);
}

// Give all that is waiting to `send`, in one packet at least.
void net_channel_flush(NetChannel& self, double now, double sim_time, const std::function<void(const mu::Vec<uint8_t>&)>& send);

// packet: after its NetPacketKind. False if it isn't of this session, or an old one.
bool net_channel_receive(NetChannel& self, double now, NetStream& packet, const std::function<void(NetMessage, NetStream&)>& handle);
