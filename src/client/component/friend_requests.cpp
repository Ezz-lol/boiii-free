#include <std_include.hpp>

#include "friend_requests.hpp"

#include "auth.hpp"

#include <utils/cryptography.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace friend_requests {
namespace {
constexpr const char *FRIENDS_FILE = "boiii_players/user/friends.json";
constexpr const char *MASTER_SERVER_FILE =
    "boiii_players/user/master_servers.txt";
constexpr std::string_view DEFAULT_MASTERS[] = {"master.ezz.lol:20810",
                                                "m.ezz.lol:20810"};
constexpr DWORD RECEIVE_TIMEOUT_MS = 1500;
constexpr size_t MAX_NAME_LENGTH = 32;

std::mutex transaction_mutex;

struct winsock_init {
  winsock_init() {
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
  }
};

std::string clean_name(const std::string &name) {
  std::string result;
  for (const char character : name) {
    if (static_cast<unsigned char>(character) < 0x20)
      continue;
    result.push_back(character);
    if (result.size() >= MAX_NAME_LENGTH)
      break;
  }
  return result;
}

std::vector<std::string> master_hosts() {
  std::vector<std::string> hosts;
  std::string data;
  if (utils::io::read_file(MASTER_SERVER_FILE, &data)) {
    for (std::string line : utils::string::split(data, '\n')) {
      utils::string::trim(line);
      if (!line.empty() && !line.starts_with("#") && !line.starts_with("//"))
        hosts.push_back(line);
    }
  }
  if (hosts.empty())
    for (const std::string_view host : DEFAULT_MASTERS)
      hosts.emplace_back(host);
  return hosts;
}

std::vector<sockaddr_in> master_addresses() {
  std::vector<sockaddr_in> addresses;
  for (const std::string &host : master_hosts()) {
    std::string name = host;
    std::string port = "20810";
    const size_t separator = host.rfind(':');
    if (separator != std::string::npos) {
      name = host.substr(0, separator);
      port = host.substr(separator + 1);
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *result{};
    if (getaddrinfo(name.c_str(), port.c_str(), &hints, &result) != 0)
      continue;

    for (const addrinfo *entry = result; entry; entry = entry->ai_next) {
      sockaddr_in address{};
      std::memcpy(&address, entry->ai_addr,
                  std::min<size_t>(sizeof(address), entry->ai_addrlen));
      const bool known =
          std::ranges::any_of(addresses, [&](const sockaddr_in &other) {
            return other.sin_addr.s_addr == address.sin_addr.s_addr &&
                   other.sin_port == address.sin_port;
          });
      if (!known)
        addresses.push_back(address);
    }
    freeaddrinfo(result);
  }
  return addresses;
}

class master_connection {
public:
  explicit master_connection(const sockaddr_in &address) : address_(address) {
    static winsock_init init{};
    socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_ != INVALID_SOCKET) {
      const DWORD timeout = RECEIVE_TIMEOUT_MS;
      setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char *>(&timeout), sizeof(timeout));
    }
  }

  ~master_connection() {
    if (socket_ != INVALID_SOCKET)
      closesocket(socket_);
  }

  master_connection(const master_connection &) = delete;
  master_connection &operator=(const master_connection &) = delete;

  bool send(const std::string &command, const std::string &data) const {
    if (socket_ == INVALID_SOCKET)
      return false;
    const std::string packet = "\xFF\xFF\xFF\xFF" + command + " " + data;
    return sendto(socket_, packet.data(), static_cast<int>(packet.size()), 0,
                  reinterpret_cast<const sockaddr *>(&address_),
                  sizeof(address_)) == static_cast<int>(packet.size());
  }

  std::optional<std::string> receive(const std::string &command) const {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(RECEIVE_TIMEOUT_MS);
    while (std::chrono::steady_clock::now() < deadline) {
      std::optional<std::pair<std::string, std::string>> packet =
          receive_any(deadline);
      if (!packet)
        return std::nullopt;
      if (packet->first == command)
        return std::move(packet->second);
    }
    return std::nullopt;
  }

  std::optional<std::pair<std::string, std::string>>
  receive_any(const std::chrono::steady_clock::time_point deadline) const {
    if (socket_ == INVALID_SOCKET)
      return std::nullopt;

    std::string buffer(0x4000, '\0');
    while (std::chrono::steady_clock::now() < deadline) {
      sockaddr_in from{};
      int from_length = sizeof(from);
      const int length =
          recvfrom(socket_, buffer.data(), static_cast<int>(buffer.size()), 0,
                   reinterpret_cast<sockaddr *>(&from), &from_length);
      if (length <= 0)
        return std::nullopt;
      if (from.sin_addr.s_addr != address_.sin_addr.s_addr ||
          from.sin_port != address_.sin_port || length < 4 ||
          std::memcmp(buffer.data(), "\xFF\xFF\xFF\xFF", 4) != 0)
        continue;

      const std::string_view packet(buffer.data() + 4,
                                    static_cast<size_t>(length - 4));
      const size_t separator = packet.find_first_of(" \n");
      return std::make_pair(std::string(packet.substr(0, separator)),
                            separator == std::string_view::npos
                                ? std::string{}
                                : std::string(packet.substr(separator + 1)));
    }
    return std::nullopt;
  }

private:
  SOCKET socket_{INVALID_SOCKET};
  sockaddr_in address_{};
};

std::optional<std::string> signed_request(const std::string &action,
                                          const uint64_t target,
                                          const std::string &own_name,
                                          const std::string &reply) {
  std::scoped_lock lock(transaction_mutex);

  const std::string public_key = auth::get_public_key();
  if (public_key.empty())
    return std::nullopt;

  for (const sockaddr_in &address : master_addresses()) {
    master_connection connection(address);

    if (!connection.send("friendChallenge", "1"))
      continue;

    std::optional<std::string> nonce = connection.receive("friendChallenge");
    if (!nonce || nonce->empty())
      continue;
    utils::string::trim(*nonce);

    const std::string message = *nonce + " " + action + " " +
                                std::to_string(target) + " " +
                                clean_name(own_name);
    const std::string signature = auth::sign_message(message);
    utils::cryptography::ecc::key public_key_check{};
    public_key_check.set(public_key);
    if (signature.empty() || !utils::cryptography::ecc::verify_message(
                                 public_key_check, message, signature))
      return reply == "friendResult"
                 ? std::optional<std::string>(action + " 0 badkey")
                 : std::nullopt;

    const std::string payload =
        "1 " + utils::cryptography::base64::encode(public_key) + " " +
        utils::cryptography::base64::encode(signature) + " " + message;
    if (!connection.send("friendRequest", payload))
      continue;

    if (std::optional<std::string> response = connection.receive(reply))
      return response;
  }

  return std::nullopt;
}

std::vector<std::string> split_fields(const std::string &line, size_t count,
                                      std::string *rest) {
  std::vector<std::string> fields;
  size_t position = 0;
  while (fields.size() < count && position < line.size()) {
    const size_t end = line.find(' ', position);
    fields.push_back(line.substr(position, end - position));
    if (end == std::string::npos) {
      position = line.size();
      break;
    }
    position = end + 1;
  }
  if (rest)
    *rest = position < line.size() ? line.substr(position) : std::string{};
  return fields;
}

snapshot parse_list(const std::string &data) {
  snapshot result{};
  const std::vector<std::string> lines = utils::string::split(data, '\n');
  if (lines.empty() || !lines[0].starts_with("1 "))
    return result;

  result.ok = true;
  for (size_t i = 1; i < lines.size(); ++i) {
    std::string rest;
    const std::string &line = lines[i];
    if (line.starts_with("ev ")) {
      const std::vector<std::string> fields = split_fields(line, 4, &rest);
      if (fields.size() < 4)
        continue;
      friend_event event{};
      event.event_id = std::strtoull(fields[1].c_str(), nullptr, 10);
      event.accepted = fields[2] == "acc";
      event.id = std::strtoull(fields[3].c_str(), nullptr, 10);
      event.name = rest;
      if (event.event_id && event.id)
        result.events.push_back(std::move(event));
      continue;
    }

    const bool incoming = line.starts_with("in ");
    if (!incoming && !line.starts_with("out "))
      continue;
    const std::vector<std::string> fields = split_fields(line, 3, &rest);
    if (fields.size() < 3)
      continue;
    request_entry entry{};
    entry.id = std::strtoull(fields[1].c_str(), nullptr, 10);
    entry.time = std::strtoll(fields[2].c_str(), nullptr, 10);
    entry.name = rest;
    if (!entry.id)
      continue;
    (incoming ? result.incoming : result.outgoing).push_back(std::move(entry));
  }
  return result;
}

uint64_t read_id(const rapidjson::Value &item) {
  if (!item.IsObject())
    return 0;
  for (const char *key : {"steam_id", "xuid"}) {
    const auto member = item.FindMember(key);
    if (member == item.MemberEnd())
      continue;
    if (member->value.IsUint64())
      return member->value.GetUint64();
    if (member->value.IsString())
      return std::strtoull(member->value.GetString(), nullptr, 10);
  }
  return 0;
}

rapidjson::Document read_friends() {
  rapidjson::Document doc;
  std::string data;
  if (!utils::io::read_file(FRIENDS_FILE, &data) || data.empty() ||
      doc.Parse(data.c_str()).HasParseError() || !doc.IsArray())
    doc.SetArray();
  return doc;
}

void write_friends(const rapidjson::Document &doc) {
  rapidjson::StringBuffer buffer;
  rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
  doc.Accept(writer);
  utils::io::write_file(FRIENDS_FILE,
                        std::string(buffer.GetString(), buffer.GetSize()));
}
} // namespace

snapshot sync(const std::string &own_name, const event_handler &apply) {
  const std::optional<std::string> data =
      signed_request("list", 0, own_name, "friendList");
  if (!data)
    return {};

  snapshot result = parse_list(*data);
  if (!result.ok || result.events.empty())
    return result;

  uint64_t last_event{};
  for (const friend_event &event : result.events) {
    if (apply)
      apply(event);
    last_event = std::max(last_event, event.event_id);
  }

  signed_request("ack", last_event, own_name, "friendResult");
  return result;
}

std::string send_action(const std::string &action, const uint64_t target,
                        const std::string &own_name) {
  const std::optional<std::string> response =
      signed_request(action, target, own_name, "friendResult");
  if (!response)
    return {};

  std::string rest;
  const std::vector<std::string> fields = split_fields(*response, 2, &rest);
  if (fields.size() < 2 || fields[0] != action)
    return "invalid";
  utils::string::trim(rest);
  return rest;
}

std::vector<presence> lookup_presence(const std::vector<uint64_t> &ids) {
  std::vector<presence> result;
  if (ids.empty())
    return result;

  std::scoped_lock lock(transaction_mutex);
  std::string token = "launcher";
  for (int i = 0; i < 8; ++i)
    token.push_back(
        "0123456789abcdef"[utils::cryptography::random::get_integer() % 16]);

  for (const sockaddr_in &address : master_addresses()) {
    master_connection connection(address);

    for (const uint64_t id : ids)
      connection.send("friendLookup", "1 " + token + " " + std::to_string(id));

    std::unordered_map<uint64_t, presence> answers;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(RECEIVE_TIMEOUT_MS);
    while (answers.size() < ids.size()) {
      std::optional<std::pair<std::string, std::string>> packet =
          connection.receive_any(deadline);
      if (!packet)
        break;

      const std::vector<std::string> fields =
          split_fields(packet->second, 5, nullptr);
      if (fields.size() < 3 || fields[0] != "1" || fields[1] != token)
        continue;

      presence entry{};
      entry.id = std::strtoull(fields[2].c_str(), nullptr, 10);
      if (!entry.id)
        continue;
      if (packet->first == "friendOnline") {
        entry.state = presence_state::online;
      } else if (packet->first == "friendPresence" && fields.size() >= 5) {
        entry.state = presence_state::joinable;
        entry.secret = "ezz:1:" + fields[3] + ":" + fields[4] + ":" + fields[2];
      } else if (packet->first != "friendOffline") {
        continue;
      }
      answers[entry.id] = std::move(entry);
    }

    if (answers.empty())
      continue;
    for (auto &[_, entry] : answers)
      result.push_back(std::move(entry));
    return result;
  }

  return result;
}

std::vector<profile> lookup_profiles(const std::vector<uint64_t> &ids) {
  std::vector<profile> result;
  if (ids.empty())
    return result;

  std::scoped_lock lock(transaction_mutex);
  for (const sockaddr_in &address : master_addresses()) {
    master_connection connection(address);

    std::string request = "1";
    for (size_t i = 0; i < ids.size() && i < 64; ++i)
      request += " " + std::to_string(ids[i]);
    if (!connection.send("friendProfiles", request))
      continue;

    const std::optional<std::string> response =
        connection.receive("friendProfiles");
    if (!response)
      continue;

    const std::vector<std::string> lines =
        utils::string::split(*response, '\n');
    for (size_t i = 1; i < lines.size(); ++i) {
      std::string rest;
      const std::vector<std::string> fields = split_fields(lines[i], 3, &rest);
      if (fields.size() < 3)
        continue;
      profile entry{};
      entry.id = std::strtoull(fields[0].c_str(), nullptr, 10);
      entry.steam_id = std::strtoull(fields[1].c_str(), nullptr, 10);
      entry.online = fields[2] == "1";
      entry.name = rest;
      if (entry.id)
        result.push_back(std::move(entry));
    }
    return result;
  }
  return result;
}

void add_local_friend(const uint64_t id, const std::string &name) {
  if (!id || id == auth::get_client_guid())
    return;

  rapidjson::Document doc = read_friends();
  for (rapidjson::Value &item : doc.GetArray()) {
    if (read_id(item) != id)
      continue;
    if (!name.empty() && item.HasMember("name") && item["name"].IsString())
      item["name"].SetString(name.c_str(), doc.GetAllocator());
    write_friends(doc);
    return;
  }

  rapidjson::Value entry(rapidjson::kObjectType);
  entry.AddMember("steam_id", rapidjson::Value(id), doc.GetAllocator());
  entry.AddMember("name",
                  rapidjson::Value(name.empty() ? "Unknown" : name.c_str(),
                                   doc.GetAllocator()),
                  doc.GetAllocator());
  doc.PushBack(entry, doc.GetAllocator());

  std::error_code ec;
  std::filesystem::create_directories(
      std::filesystem::path(FRIENDS_FILE).parent_path(), ec);
  write_friends(doc);
}

void remove_local_friend(const uint64_t id) {
  rapidjson::Document doc = read_friends();
  bool changed{};
  for (rapidjson::SizeType i = 0; i < doc.Size();) {
    if (read_id(doc[i]) == id) {
      doc.Erase(doc.Begin() + i);
      changed = true;
    } else {
      ++i;
    }
  }
  if (changed)
    write_friends(doc);
}
} // namespace friend_requests
