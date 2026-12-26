#pragma once

#include <cstdint>
#include <memory>

#include <mu/utils.h>

// UDP sockets of POSIX and Winsock that never block. In a browser a WebSocket to the server of the page takes their place.
// shortcut: IPv4 only, add AF_INET6 when somebody can't play without it

struct NetAddress {
	uint32_t ip; // 127.0.0.1 is 0x7F000001
	uint16_t port;
	bool operator==(const NetAddress&) const = default;
};
constexpr uint32_t NET_IP_LOOPBACK = 0x7F000001, NET_IP_ANY = 0;

mu::Str net_address_str(const NetAddress& self); // "127.0.0.1:7915"

// "a.b.c.d", false if it's something else
bool net_ip_parse(mu::StrView str, uint32_t& ip);

// "host" or "host:port", port stays if there is none. False if it's malformed.
bool net_host_parse(mu::StrView str, mu::Str& host, uint16_t& port);

struct NetSocket {
	intptr_t handle = -1;
};

// port 0 -> any free one, see net_socket_port(). Returns what went wrong, or an empty string.
mu::Str net_socket_open(NetSocket& self, const NetAddress& address);
void net_socket_close(NetSocket& self);
uint16_t net_socket_port(const NetSocket& self);

// a packet that can't be sent now is lost, as any other may be
void net_socket_send(const NetSocket& self, const NetAddress& to, const uint8_t* data, size_t size);

// bytes of the next packet, 0 if there is none. What is longer than size is cut.
size_t net_socket_receive(const NetSocket& self, NetAddress& from, uint8_t* data, size_t size);

// The address of a name, asked from the system by another thread because that may take many seconds.
struct NetLookup;
std::shared_ptr<NetLookup> net_lookup_start(const mu::Str& host);
bool net_lookup_done(const NetLookup& self, bool& found, uint32_t& ip); // false as long as nobody answered

// Sends packets, or loses and delays them as a bad network does, for tests.
struct NetLink {
	NetSocket socket;
	float loss;     // part of the packets, 0..1
	float latency;  // seconds
	float jitter;   // seconds, up to that much is added, so packets overtake each other

	struct Delayed {
		double time;
		NetAddress to;
		mu::Vec<uint8_t> data;
	};
	mu::Vec<Delayed> delayed;
	uint32_t random_state = 1;
};

void net_link_send(NetLink& self, double now, const NetAddress& to, const uint8_t* data, size_t size);
void net_link_update(NetLink& self, double now); // sends what waited long enough
