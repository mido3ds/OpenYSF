#include "net_socket.h"

#include <atomic>
#include <cstring>
#include <string>
#include <thread>

#ifdef OS_WINDOWS
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <winsock2.h>
	#include <ws2tcpip.h>
	using socklen_t = int;
	static void _close(intptr_t handle) { closesocket((SOCKET) handle); }
	static int _last_error() { return WSAGetLastError(); }
#else
	#include <arpa/inet.h>
	#include <cerrno>
	#include <fcntl.h>
	#include <netdb.h>
	#include <netinet/in.h>
	#include <sys/socket.h>
	#include <unistd.h>
	using SOCKET = int;
	static void _close(intptr_t handle) { close((int) handle); }
	static int _last_error() { return errno; }
#endif
#ifdef __EMSCRIPTEN__
	#include <emscripten.h>
#endif

#ifndef __EMSCRIPTEN__
static bool _system_init() {
#ifdef OS_WINDOWS
	static const bool ok = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data) == 0; }(); // until the program ends
	return ok;
#else
	return true;
#endif
}
#endif

static sockaddr_in _to_sockaddr(const NetAddress& self) {
	sockaddr_in out {};
	out.sin_family = AF_INET;
	out.sin_addr.s_addr = htonl(self.ip);
	out.sin_port = htons(self.port);
	return out;
}

mu::Str net_address_str(const NetAddress& self) {
	return mu::str_format("{}.{}.{}.{}:{}", self.ip >> 24, self.ip >> 16 & 255, self.ip >> 8 & 255, self.ip & 255, self.port);
}

bool net_ip_parse(mu::StrView str, uint32_t& ip) {
	in_addr address;
	if (inet_pton(AF_INET, std::string(str).c_str(), &address) != 1) {
		return false;
	}
	ip = ntohl(address.s_addr);
	return true;
}

bool net_host_parse(mu::StrView str, mu::Str& host, uint16_t& port) {
	const auto colon = str.find(':');
	host = mu::Str(str.substr(0, colon));
	if (colon != mu::StrView::npos) {
		uint32_t number = 0;
		const auto digits = str.substr(colon + 1);
		for (const char c : digits) {
			if (c < '0' || c > '9' || number > 65535) {
				return false;
			}
			number = number * 10 + (c - '0');
		}
		if (digits.empty() || number == 0 || number > 65535) {
			return false;
		}
		port = number;
	}
	return !host.empty() && host.size() < 256; // the longest name that DNS allows
}

#ifdef __EMSCRIPTEN__

// Browsers have no UDP. page.js sends each packet to whoever the page is from, and tools/web_serve.py passes it on to the only server that a
// page can play at. So nobody looks at addresses, all that arrives is from there.

static NetAddress server_of_page;

mu::Str net_socket_open(NetSocket& self, const NetAddress&) {
	self.handle = EM_ASM_INT({ return Module.net_open?.() ? 1 : -1; });
	return self.handle == -1 ? "this page has no server to play at" : "";
}

void net_socket_close(NetSocket& self) {
	if (self.handle != -1) {
		EM_ASM({ Module.net_close(); });
		self.handle = -1;
	}
}

uint16_t net_socket_port(const NetSocket&) {
	return 0;
}

void net_socket_send(const NetSocket&, const NetAddress& to, const uint8_t* data, size_t size) {
	server_of_page = to;
	EM_ASM({ Module.net_send($0, $1); }, data, size);
}

size_t net_socket_receive(const NetSocket&, NetAddress& from, uint8_t* data, size_t size) {
	from = server_of_page;
	return EM_ASM_INT({ return Module.net_receive($0, $1); }, data, size);
}

#else

mu::Str net_socket_open(NetSocket& self, const NetAddress& address) {
	if (!_system_init()) {
		return "this computer has no network";
	}
	const auto handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef OS_WINDOWS
	const bool ok = handle != INVALID_SOCKET;
	u_long on = 1;
	const bool non_blocking = ok && ioctlsocket(handle, FIONBIO, &on) == 0;
#else
	const bool ok = handle >= 0;
	const bool non_blocking = ok && fcntl(handle, F_SETFL, O_NONBLOCK) == 0 && fcntl(handle, F_SETFD, FD_CLOEXEC) == 0;
#endif
	if (!ok) {
		return mu::str_format("can't make a socket, error {}", _last_error());
	}
	self.handle = (intptr_t) handle;

	const auto sockaddr_ = _to_sockaddr(address);
	if (!non_blocking || bind(handle, (const sockaddr*) &sockaddr_, sizeof(sockaddr_)) != 0) {
		const int error = _last_error();
		net_socket_close(self);
		return mu::str_format("can't use {}, maybe another program does, error {}", net_address_str(address), error);
	}
	return {};
}

void net_socket_close(NetSocket& self) {
	if (self.handle != -1) {
		_close(self.handle);
		self.handle = -1;
	}
}

uint16_t net_socket_port(const NetSocket& self) {
	sockaddr_in address {};
	socklen_t size = sizeof(address);
	return getsockname((SOCKET) self.handle, (sockaddr*) &address, &size) == 0 ? ntohs(address.sin_port) : 0;
}

void net_socket_send(const NetSocket& self, const NetAddress& to, const uint8_t* data, size_t size) {
	const auto address = _to_sockaddr(to);
	(void) sendto((SOCKET) self.handle, (const char*) data, (int) size, 0, (const sockaddr*) &address, sizeof(address));
}

size_t net_socket_receive(const NetSocket& self, NetAddress& from, uint8_t* data, size_t size) {
	// Windows reports here that somebody we sent to is gone, there may be others behind that
	for (int errors = 0; errors < 64; errors++) {
		sockaddr_in address {};
		socklen_t address_size = sizeof(address);
		const auto received = recvfrom((SOCKET) self.handle, (char*) data, (int) size, 0, (sockaddr*) &address, &address_size);
		if (received > 0) {
			from = NetAddress { ntohl(address.sin_addr.s_addr), ntohs(address.sin_port) };
			return (size_t) received;
		}
#ifdef OS_WINDOWS
		if (received < 0 && _last_error() == WSAEWOULDBLOCK) {
			return 0;
		}
#else
		if (received < 0 && (_last_error() == EAGAIN || _last_error() == EWOULDBLOCK)) {
			return 0;
		}
#endif
	}
	return 0;
}

#endif

///////////////////////////// names /////////////////////////////

struct NetLookup {
	std::atomic<bool> done;
	bool found;
	uint32_t ip;
};

std::shared_ptr<NetLookup> net_lookup_start(const mu::Str& host) {
	auto self = std::make_shared<NetLookup>();
	if (net_ip_parse(host, self->ip)) {
		self->found = true;
		self->done = true;
		return self;
	}
#ifdef __EMSCRIPTEN__
	self->ip = NET_IP_LOOPBACK; // see server_of_page
	self->found = self->done = true;
#else
	if (!_system_init()) {
		self->done = true;
		return self;
	}
	// nobody waits for it when the user gives up, it only keeps `self`
	std::thread([self, name = std::string(host)] {
		addrinfo hints {}, *all = nullptr;
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_DGRAM;
		if (getaddrinfo(name.c_str(), nullptr, &hints, &all) == 0 && all != nullptr) {
			sockaddr_in address;
			memcpy(&address, all->ai_addr, sizeof(address));
			self->ip = ntohl(address.sin_addr.s_addr);
			self->found = true;
		}
		if (all) {
			freeaddrinfo(all);
		}
		self->done = true;
	}).detach();
#endif
	return self;
}

bool net_lookup_done(const NetLookup& self, bool& found, uint32_t& ip) {
	if (!self.done) {
		return false;
	}
	found = self.found;
	ip = self.ip;
	return true;
}

///////////////////////////// link /////////////////////////////

static float _random(uint32_t& state) { // 0..1, https://en.wikipedia.org/wiki/Xorshift
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return (state >> 8) / 16777216.0f;
}

void net_link_send(NetLink& self, double now, const NetAddress& to, const uint8_t* data, size_t size) {
	if (self.loss > 0 && _random(self.random_state) < self.loss) {
		return;
	}
	const double delay = self.latency + (self.jitter > 0 ? self.jitter * _random(self.random_state) : 0);
	if (delay > 0) {
		self.delayed.push_back({ .time = now + delay, .to = to, .data = {data, data + size} });
	} else {
		net_socket_send(self.socket, to, data, size);
	}
}

void net_link_update(NetLink& self, double now) {
	std::erase_if(self.delayed, [&](const NetLink::Delayed& packet) {
		if (packet.time > now) {
			return false;
		}
		net_socket_send(self.socket, packet.to, packet.data.data(), packet.data.size());
		return true;
	});
}
