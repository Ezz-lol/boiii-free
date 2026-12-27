#pragma once

#include <game/game.hpp>

#include <functional>

namespace network_password {
bool is_password_set();

// Host side: whether this sender may join. True for everyone when no password
// is set. Otherwise only for our own game, bots, and addresses that proved they
// know the password
bool may_join(const game::net::netadr_t &sender);

enum class result : uint8_t { ACCEPTED, REFUSED, NO_ANSWER };
using result_callback = std::function<void(result)>;

// Joiner side: proves to the host that we know the password, then calls back on
// the main thread. A newer call replaces one that is still waiting, whose
// callback then never runs
void prove_to_host(const game::net::netadr_t &host, result_callback callback);
} // namespace network_password
