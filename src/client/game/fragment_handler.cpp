#include <std_include.hpp>

#include "fragment_handler.hpp"
#include "fragment_reassembler.hpp"

namespace game::fragment_handler {
namespace {
utils::concurrency::container<reassembler<net::netadr_t>> incomplete_packets{};

std::vector<std::string> construct_fragments(const void *data,
                                             const size_t length) {
  std::vector<std::string> fragments{};

  for (size_t i = 0; i < length; i += MAX_FRAGMENT_SIZE) {
    const auto current_fragment_size = std::min(length - i, MAX_FRAGMENT_SIZE);

    std::string fragment(static_cast<const char *>(data) + i,
                         current_fragment_size);
    fragments.push_back(std::move(fragment));
  }

  return fragments;
}
} // namespace

bool handle(const net::netadr_t &target, utils::byte_buffer &buffer,
            std::string &final_packet) {
  const auto fragment_id = buffer.read<uint64_t>();
  const size_t fragment_count = buffer.read<uint32_t>();
  const size_t fragment_index = buffer.read<uint32_t>();

  auto fragment_data = buffer.get_remaining_data();

  return incomplete_packets.access<bool>(
      [&](reassembler<net::netadr_t> &packets) {
        return packets.add(target, fragment_id, fragment_count, fragment_index,
                           std::move(fragment_data),
                           std::chrono::steady_clock::now(), final_packet);
      });
}

void clean() {
  incomplete_packets.access([](reassembler<net::netadr_t> &packets) {
    packets.clean(std::chrono::steady_clock::now());
  });
}

void fragment_data(
    const void *data, const size_t size,
    const std::function<void(const utils::byte_buffer &buffer)> &callback) {
  static std::atomic_uint64_t current_id{0};
  const auto id = current_id++;

  const auto fragments = construct_fragments(data, size);

  for (size_t i = 0; i < fragments.size(); ++i) {
    utils::byte_buffer buffer{};
    buffer.write(id);
    buffer.write(static_cast<uint32_t>(fragments.size()));
    buffer.write(static_cast<uint32_t>(i));

    auto &fragment = fragments.at(i);
    buffer.write(fragment.data(), fragment.size());

    callback(buffer);
  }
}
} // namespace game::fragment_handler
