#include "net_channel.h"

#include <algorithm>

void net_channel_push(NetChannel& self, NetMessage kind, const mu::Vec<uint8_t>& content, bool reliable) {
	mu_assert(content.size() <= NET_MESSAGE_MAX);
	self.has_news = true;
	mu::Vec<uint8_t> bytes;
	bytes.reserve(content.size() + 3);
	auto stream = net_stream_writer(bytes);
	auto kind_number = (uint8_t) kind;
	auto size = (uint16_t) content.size();
	net_sync(stream, kind_number);
	net_sync(stream, size);
	bytes.insert(bytes.end(), content.begin(), content.end());

	if (reliable) {
		if (self.unconfirmed.size() >= NET_UNCONFIRMED_MAX) {
			self.overflowed = true;
			return;
		}
		self.unconfirmed.push_back({ .id = ++self.last_id_out, .bytes = std::move(bytes) });
	} else if (self.unreliable.size() + bytes.size() <= NET_UNRELIABLE_MAX) {
		self.unreliable.insert(self.unreliable.end(), bytes.begin(), bytes.end());
	}
}

void net_channel_flush(NetChannel& self, double now, double sim_time, const std::function<void(const mu::Vec<uint8_t>&)>& send) {
	size_t pos = 0; // in `unreliable`
	bool is_first = true;
	do {
		mu::Vec<uint8_t> packet(mu::memory::tmp());
		packet.reserve(NET_PACKET_MAX);
		auto stream = net_stream_writer(packet);
		uint32_t magic = NET_MAGIC;
		auto kind = (uint8_t) NetPacketKind::DATA;
		net_sync(stream, magic);
		net_sync(stream, kind);
		net_sync(stream, self.session);
		net_sync(stream, ++self.last_packet_out);
		net_sync(stream, now);
		double echo = self.last_packet_in ? self.peer_time + (now - self.last_heard) : -1; // as if it was sent back at once
		net_sync(stream, echo);
		net_sync(stream, sim_time);
		net_sync(stream, self.last_id_in);

		uint32_t first_id = self.unconfirmed.empty() ? 0 : self.unconfirmed[0].id;
		net_sync(stream, first_id);
		const size_t count_pos = packet.size();
		uint8_t count = 0;
		net_sync(stream, count);
		for (const auto& message : self.unconfirmed) {
			if (!is_first || count == 255 || packet.size() + message.bytes.size() > NET_PACKET_MAX) {
				break;
			}
			packet.insert(packet.end(), message.bytes.begin(), message.bytes.end());
			count++;
		}
		packet[count_pos] = count;

		while (pos < self.unreliable.size()) {
			const size_t size = 3 + (self.unreliable[pos+1] | self.unreliable[pos+2] << 8);
			if (packet.size() + size > NET_PACKET_MAX) {
				break;
			}
			packet.insert(packet.end(), self.unreliable.begin() + pos, self.unreliable.begin() + pos + size);
			pos += size;
		}
		send(packet);
		is_first = false;
	} while (pos < self.unreliable.size());

	self.unreliable.clear();
	self.has_news = false;
	self.last_sent = now;
}

// false if there is none
static bool _message_read(NetStream& packet, NetMessage& kind, NetStream& content) {
	uint8_t kind_number = 0;
	uint16_t size = 0;
	net_sync(packet, kind_number);
	net_sync(packet, size);
	if (packet.failed || packet.size - packet.pos < size) {
		packet.failed = true;
		return false;
	}
	kind = (NetMessage) kind_number;
	content = net_stream_reader(packet.in + packet.pos, size);
	packet.pos += size;
	return true;
}

bool net_channel_receive(NetChannel& self, double now, NetStream& packet, const std::function<void(NetMessage, NetStream&)>& handle) {
	uint64_t session;
	uint32_t number, confirmed, first_id;
	double time, echo, sim_time;
	uint8_t count;
	net_sync(packet, session);
	net_sync(packet, number);
	net_sync(packet, time);
	net_sync(packet, echo);
	net_sync(packet, sim_time);
	net_sync(packet, confirmed);
	net_sync(packet, first_id);
	net_sync(packet, count);
	// one that was overtaken has nothing new: what is reliable comes again, and the rest is outdated
	if (packet.failed || session != self.session || number <= self.last_packet_in) {
		return false;
	}

	self.last_packet_in = number;
	self.last_heard = now;
	self.peer_time = time;
	self.peer_sim_time = sim_time;
	if (echo >= 0) {
		const float sample = clamp(now - echo, 0.0, 10.0);
		self.round_trip = self.round_trip < 0 ? sample : glm::mix(self.round_trip, sample, 0.1f);
	}
	if (confirmed <= self.last_id_out) {
		std::erase_if(self.unconfirmed, [confirmed](const auto& message) { return message.id <= confirmed; });
	}

	for (int i = 0; i < count; i++) {
		NetMessage kind;
		NetStream content;
		if (!_message_read(packet, kind, content)) {
			self.malformed++;
			return true;
		}
		// the ones before it were here already, or it comes again after the ones that are missing
		if (first_id + i == self.last_id_in + 1) {
			self.last_id_in++;
			handle(kind, content);
			self.malformed += content.failed;
		}
	}
	while (!net_stream_ended(packet)) {
		NetMessage kind;
		NetStream content;
		if (!_message_read(packet, kind, content)) {
			self.malformed++;
			return true;
		}
		handle(kind, content);
		self.malformed += content.failed;
	}
	return true;
}
