#include <std_include.hpp>

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include "network.hpp"
#include "network_password.hpp"
#include "scheduler.hpp"

#include <utils/concurrency.hpp>
#include <utils/password_gate.hpp>

// Joining a host with a network password goes like this. Both sides must have
// the same net_password, and it is never sent:
//
//   joiner: netPasswordRequest <nonce>
//   host:   netPasswordChallenge <nonce> <challenge>
//   joiner: netPasswordProof <nonce> <HMAC-SHA-256>
//   host:   netPasswordResult <nonce> <1 or 0>
//
// The host then lets that address and port in. It checks this itself wherever
// another PC can join, so a joining game that skips all this is refused
namespace network_password {
namespace {
namespace gate = utils::password_gate;

constexpr std::chrono::milliseconds RESEND_INTERVAL = 500ms;
constexpr std::chrono::seconds PROOF_TIMEOUT = 5s;

game::EngineDependentDvar net_password_dvar;

utils::concurrency::container<gate::gate> host_gate;

struct attempt {
  game::net::netadr_t host{};
  gate::nonce nonce{};
  std::optional<gate::proof> proof;
  std::chrono::steady_clock::time_point deadline;
  result_callback callback;
};

utils::concurrency::container<std::optional<attempt>> joining;

std::string get_password() {
  return net_password_dvar
             ? std::string(net_password_dvar.get_string().value_or(""))
             : std::string{};
}

// netadr_t holds the IP in network byte order, the gate takes host byte order
gate::endpoint to_endpoint(const game::net::netadr_t &address) {
  return {ntohl(address.addr), address.port};
}

// Splits "<nonce> <rest>"
std::optional<std::pair<gate::nonce, std::string_view>>
read_nonce(const network::data_view &data) {
  const std::string_view text(reinterpret_cast<const char *>(data.data()),
                              data.size());
  const size_t separator = std::min(text.find(' '), text.size());
  gate::nonce nonce{};
  if (!gate::from_hex(text.substr(0, separator), nonce)) {
    return std::nullopt;
  }
  return std::pair{nonce, separator < text.size() ? text.substr(separator + 1)
                                                  : std::string_view{}};
}

void send_with_nonce(const game::net::netadr_t &target,
                     const std::string &command, const gate::nonce &nonce,
                     const std::string &data = {}) {
  std::string payload = gate::to_hex(nonce);
  if (!data.empty()) {
    payload.append(" ").append(data);
  }
  network::send(target, command, payload);
}

void send_result(const game::net::netadr_t &target, const gate::nonce &nonce,
                 const bool accepted) {
  send_with_nonce(target, "netPasswordResult", nonce, accepted ? "1" : "0");
}

// Host <- joiner
void handle_request(const game::net::netadr_t &sender,
                    const network::data_view &data, game::LocalClientNum_t) {
  const auto message = read_nonce(data);
  if (!message || !network::is_ip_address(sender)) {
    return;
  }

  if (!is_password_set()) {
    send_result(sender, message->first, true);
    return;
  }

  // No answer when the sender has to wait, so it can't be used to flood anyone
  const std::optional<gate::challenge> challenge =
      host_gate.access<std::optional<gate::challenge>>([&](gate::gate &g) {
        g.set_password(get_password());
        return g.issue(to_endpoint(sender), message->first, gate::clock::now());
      });
  if (challenge) {
    send_with_nonce(sender, "netPasswordChallenge", message->first,
                    gate::to_hex(*challenge));
  }
}

// Host <- joiner
void handle_proof(const game::net::netadr_t &sender,
                  const network::data_view &data, game::LocalClientNum_t) {
  const auto message = read_nonce(data);
  gate::proof proof{};
  if (!message || !network::is_ip_address(sender) ||
      !gate::from_hex(message->second, proof)) {
    return;
  }

  const gate::endpoint client = to_endpoint(sender);
  const gate::clock::time_point now = gate::clock::now();
  const bool challenged = host_gate.access<bool>(
      [&](const gate::gate &g) { return g.has_challenge(client, now); });
  if (challenged) {
    // The joiner's proof covers the address it connected to, which has to be
    // ours. Otherwise another PC could pass our challenge on to someone who
    // knows the password and join with their answer
    const std::optional<game::net::netadr_t> local =
        network::get_local_address_for(sender);
    if (!local) {
      return;
    }
    host_gate.access([&](gate::gate &g) {
      g.set_password(get_password());
      g.verify(client, to_endpoint(*local), proof, now);
    });
  }

  // A resent proof has no challenge left, but still gets the right answer
  send_result(sender, message->first, may_join(sender));
}

// Joiner <- host
void handle_challenge(const game::net::netadr_t &sender,
                      const network::data_view &data, game::LocalClientNum_t) {
  const auto message = read_nonce(data);
  gate::challenge challenge{};
  if (!message || !gate::from_hex(message->second, challenge)) {
    return;
  }

  // Only answer the host we are joining, and only one challenge per attempt
  const std::optional<gate::proof> proof =
      joining.access<std::optional<gate::proof>>(
          [&](std::optional<attempt> &current) -> std::optional<gate::proof> {
            if (!current || current->proof ||
                current->nonce != message->first ||
                !network::are_addresses_equal(current->host, sender)) {
              return std::nullopt;
            }
            current->proof =
                gate::make_proof(get_password(), current->nonce, challenge,
                                 to_endpoint(current->host));
            return current->proof;
          });
  if (proof) {
    send_with_nonce(sender, "netPasswordProof", message->first,
                    gate::to_hex(*proof));
  }
}

// Joiner <- host
void handle_result(const game::net::netadr_t &sender,
                   const network::data_view &data, game::LocalClientNum_t) {
  const auto message = read_nonce(data);
  if (!message) {
    return;
  }

  const result_callback callback = joining.access<result_callback>(
      [&](std::optional<attempt> &current) -> result_callback {
        if (!current || current->nonce != message->first ||
            !network::are_addresses_equal(current->host, sender)) {
          return {};
        }
        result_callback done = std::move(current->callback);
        current.reset();
        return done;
      });
  if (callback) {
    const result outcome =
        message->second == "1" ? result::ACCEPTED : result::REFUSED;
    scheduler::once([callback, outcome] { callback(outcome); },
                    scheduler::pipeline::main);
  }
}

// Sends the current step again, as any packet can get lost
bool resend(const gate::nonce &nonce) {
  std::optional<attempt> waiting;
  result_callback timed_out;
  joining.access([&](std::optional<attempt> &current) {
    if (!current || current->nonce != nonce) {
      return;
    }
    if (std::chrono::steady_clock::now() >= current->deadline) {
      timed_out = std::move(current->callback);
      current.reset();
      return;
    }
    waiting = current;
  });

  if (timed_out) {
    timed_out(result::NO_ANSWER);
  }
  if (!waiting) {
    return scheduler::COND_END;
  }

  if (waiting->proof) {
    send_with_nonce(waiting->host, "netPasswordProof", nonce,
                    gate::to_hex(*waiting->proof));
  } else {
    send_with_nonce(waiting->host, "netPasswordRequest", nonce);
  }
  return scheduler::COND_CONTINUE;
}
} // namespace

bool is_password_set() { return !get_password().empty(); }

bool may_join(const game::net::netadr_t &sender) {
  if (!is_password_set()) {
    return true;
  }

  // Our own game and bots don't come in over the network
  if (sender.type == game::net::netadrtype_t::LOOPBACK ||
      sender.type == game::net::netadrtype_t::BOT) {
    return true;
  }
  if (!network::is_ip_address(sender)) {
    return false;
  }

  const bool admitted = host_gate.access<bool>([&](gate::gate &g) {
    g.set_password(get_password());
    return g.is_admitted(to_endpoint(sender), gate::clock::now());
  });
  if (admitted) {
    return true;
  }

  // The engine can also reach its own lobby through this PC's address. Another
  // PC claiming that address would get no replies, as they would come to us
  if (sender.port != network::get_bound_port()) {
    return false;
  }
  const std::optional<game::net::netadr_t> local =
      network::get_local_address_for(sender);
  return local && to_endpoint(*local) == to_endpoint(sender);
}

void prove_to_host(const game::net::netadr_t &host, result_callback callback) {
  attempt next{};
  next.host = host;
  next.deadline = std::chrono::steady_clock::now() + PROOF_TIMEOUT;
  next.callback = std::move(callback);
  gate::fill_random(next.nonce);

  const gate::nonce nonce = next.nonce;
  joining.access(
      [&](std::optional<attempt> &current) { current = std::move(next); });

  send_with_nonce(host, "netPasswordRequest", nonce);
  scheduler::schedule([nonce] { return resend(nonce); },
                      scheduler::pipeline::main, RESEND_INTERVAL);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("network_password");

  void post_unpack() override {
    scheduler::once(
        [] {
          net_password_dvar = game::register_dvar_string(
              "net_password", "", game::dvarFlags_e::NONE,
              "Network password for private server isolation");
        },
        scheduler::pipeline::main);

    network::on("netPasswordRequest", handle_request);
    network::on("netPasswordProof", handle_proof);

    if (game::is_client()) {
      network::on("netPasswordChallenge", handle_challenge);
      network::on("netPasswordResult", handle_result);
    }
  }
};
} // namespace network_password

REGISTER_COMPONENT(network_password::component)
