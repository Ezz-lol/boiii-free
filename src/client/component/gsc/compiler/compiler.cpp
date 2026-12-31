#include <std_include.hpp>

#include "compiler.hpp"
#include "emitter.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include <filesystem>
#include <fstream>

#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utils/nt.hpp>

namespace gsc {
namespace compiler {
namespace {
std::string try_read_file(const std::filesystem::path &path) {
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) {
    std::ifstream f(path, std::ios::binary);
    if (f.is_open()) {
      return {(std::istreambuf_iterator<char>(f)),
              std::istreambuf_iterator<char>()};
    }
  }
  return {};
}

std::pair<std::string, std::string>
resolve_insert_file(const std::string &insert_path,
                    const std::string &source_file) {
  std::string norm_path = insert_path;
  for (char &c : norm_path) {
    if (c == '\\') {
      c = '/';
    }
  }

  // 1) Relative to source file + walk up parents
  const std::filesystem::path src_dir =
      std::filesystem::path(source_file).parent_path();
  std::filesystem::path candidate = src_dir / norm_path;
  std::string result = try_read_file(candidate);
  if (!result.empty()) {
    return {result, candidate.generic_string()};
  }

  std::filesystem::path parent = src_dir;
  for (int32_t depth = 0; depth < 10 && parent.has_parent_path(); depth++) {
    parent = parent.parent_path();
    candidate = parent / norm_path;
    result = try_read_file(candidate);
    if (!result.empty()) {
      return {result, candidate.generic_string()};
    }
  }

  try {
    // 2) AppData: %localappdata%/boiii/data/ and data/scripts/
    const std::filesystem::path &appdata_data = game::get_data_path();
    candidate = appdata_data / norm_path;
    result = try_read_file(candidate);
    if (!result.empty()) {
      return {result, candidate.generic_string()};
    }

    candidate = appdata_data / "scripts" / norm_path;
    result = try_read_file(candidate);
    if (!result.empty()) {
      return {result, candidate.generic_string()};
    }

    // 3) Game folder: boiii/ and boiii/scripts/
    const std::filesystem::path &host_boiii = game::get_boiii_dir_path();
    candidate = host_boiii / norm_path;
    result = try_read_file(candidate);
    if (!result.empty()) {
      return {result, candidate.generic_string()};
    }

    candidate = host_boiii / "scripts" / norm_path;
    result = try_read_file(candidate);
    if (!result.empty()) {
      return {result, candidate.generic_string()};
    }
  } catch (...) {
  }

  return {{}, {}};
}

using define_map = std::unordered_map<std::string, std::string>;
using func_define_map =
    std::unordered_map<std::string,
                       std::pair<std::vector<std::string>, std::string>>;

// Internal preprocessor - shares macro tables across recursive #insert calls
std::string preprocess_impl(const std::string &source,
                            const std::string &filename,
                            std::unordered_set<std::string> &included_files,
                            std::string &error, define_map &defines,
                            func_define_map &func_defines) {
  const std::string canon = std::filesystem::path(filename).generic_string();
  if (included_files.contains(canon)) {
    return {};
  }
  included_files.insert(canon);

  // Conditional compilation state
  struct cond_state {
    bool active;
    bool has_matched;
  };
  std::vector<cond_state> cond_stack;

  const std::function<bool()> is_skipping = [&cond_stack]() -> bool {
    return std::ranges::any_of(cond_stack,
                               [](const cond_state &c) { return !c.active; });
  };

  const std::function<bool(const std::string &name)> is_macro_defined =
      [&](const std::string &name) -> bool {
    return defines.contains(name) || func_defines.contains(name);
  };

  std::istringstream stream(source);
  std::string output;
  output.reserve(source.size());
  std::string line;
  int32_t line_number = 0;

  while (std::getline(stream, line)) {
    line_number++;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }

    // Backslash line continuation - count joined lines to preserve line
    // numbers
    int32_t continuation_count = 0;
    while (!line.empty() && line.back() == '\\') {
      line.pop_back();
      while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
        line.pop_back();
      }
      line += ' ';
      std::string next_line;
      if (!std::getline(stream, next_line)) {
        break;
      }
      if (!next_line.empty() && next_line.back() == '\r') {
        next_line.pop_back();
      }
      size_t nws = next_line.find_first_not_of(" \t");
      if (nws != std::string::npos) {
        line += next_line.substr(nws);
      }
      continuation_count++;
    }
    line_number += continuation_count;

    size_t first_nonws = line.find_first_not_of(" \t");
    if (first_nonws != std::string::npos && line[first_nonws] == '#') {
      std::string trimmed = line.substr(first_nonws);

      // Extract directive name for conditional handling
      auto extract_directive_arg = [](const std::string &dir,
                                      size_t prefix_len) -> std::string {
        std::string rest = dir.substr(prefix_len);
        size_t i = 0;
        for (; i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'); ++i) {
        }
        size_t start = i;
        for (; i < rest.size() &&
               (std::isalnum(static_cast<unsigned char>(rest[i])) ||
                rest[i] == '_');
             ++i) {
        }
        return rest.substr(start, i - start);
      };

      // Conditional compilation directives must be processed even when
      // skipping
      if (trimmed.starts_with("#ifdef")) {
        std::string macro = extract_directive_arg(trimmed, 6);
        bool defined = is_macro_defined(macro);
        bool parent_active = !is_skipping();
        cond_stack.push_back({.active = parent_active && defined,
                              .has_matched = parent_active && defined});
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }
      if (trimmed.starts_with("#ifndef")) {
        std::string macro = extract_directive_arg(trimmed, 7);
        bool defined = is_macro_defined(macro);
        bool parent_active = !is_skipping();
        cond_stack.push_back({.active = parent_active && !defined,
                              .has_matched = parent_active && !defined});
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }
      if (trimmed.starts_with("#else")) {
        if (!cond_stack.empty()) {
          cond_state &top = cond_stack.back();
          // Check if parent scope is active
          bool parent_active = true;
          for (size_t ci = 0; ci + 1 < cond_stack.size(); ci++) {
            if (!cond_stack[ci].active) {
              parent_active = false;
              break;
            }
          }
          top.active = parent_active && !top.has_matched;
        }
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }
      if (trimmed.starts_with("#endif")) {
        if (!cond_stack.empty()) {
          cond_stack.pop_back();
        }
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }

      // All other directives are skipped when inside a false conditional
      // block
      if (is_skipping()) {
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }

      if (trimmed.starts_with("#undef")) {
        std::string macro = extract_directive_arg(trimmed, 6);
        defines.erase(macro);
        func_defines.erase(macro);
        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }

      if (trimmed.starts_with("#define")) {
        std::string rest = trimmed.substr(7);
        size_t i = 0;
        for (; i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'); ++i) {
        }
        size_t name_start = i;
        for (; i < rest.size() &&
               (std::isalnum(static_cast<unsigned char>(rest[i])) != 0 ||
                rest[i] == '_');
             ++i) {
        }
        std::string macro_name = rest.substr(name_start, i - name_start);

        if (macro_name.empty()) {
          output += '\n'; // keep line numbers
          continue;
        }

        if (i < rest.size() && rest[i] == '(') {
          i++;
          std::vector<std::string> params;
          while (i < rest.size() && rest[i] != ')') {
            for (; i < rest.size() &&
                   (rest[i] == ' ' || rest[i] == '\t' || rest[i] == ',');
                 ++i) {
            }
            size_t ps = i;
            for (; i < rest.size() && rest[i] != ',' && rest[i] != ')' &&
                   rest[i] != ' ';
                 ++i) {
            }
            if (i > ps) {
              params.push_back(rest.substr(ps, i - ps));
            }
          }
          if (i < rest.size()) {
            i++;
          }
          for (; i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'); ++i) {
          }
          std::string body = rest.substr(i);
          const size_t comment_pos = body.find("//");
          if (comment_pos != std::string::npos) {
            body = body.substr(0, comment_pos);
          }
          while (!body.empty() && (body.back() == ' ' || body.back() == '\t')) {
            body.pop_back();
          }
          func_defines[macro_name] = {params, body};
        } else {
          for (; i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'); ++i) {
          }
          std::string value = rest.substr(i);
          const size_t comment_pos = value.find("//");
          if (comment_pos != std::string::npos) {
            value = value.substr(0, comment_pos);
          }
          while (!value.empty() &&
                 (value.back() == ' ' || value.back() == '\t')) {
            value.pop_back();
          }
          defines[macro_name] = value;
        }

        output += '\n';
        for (int32_t ci = 0; ci < continuation_count; ci++) {
          output += '\n';
        }
        continue;
      }

      if (trimmed.starts_with("#insert")) {
        std::string rest = trimmed.substr(7);
        size_t i = 0;
        for (; i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'); ++i) {
        }
        std::string insert_path = rest.substr(i);
        while (!insert_path.empty() &&
               (insert_path.back() == ';' || insert_path.back() == ' ' ||
                insert_path.back() == '\t')) {
          insert_path.pop_back();
        }

        const auto [file_content, resolved_path] =
            resolve_insert_file(insert_path, filename);
        if (!file_content.empty()) {
          std::string inserted =
              preprocess_impl(file_content, resolved_path, included_files,
                              error, defines, func_defines);
          output += inserted;
          if (!inserted.empty() && inserted.back() != '\n') {
            output += '\n';
          }
          output += std::format("#line {}\n", line_number);
        } else {
          try {
            std::string normalized_path = insert_path;
            std::ranges::replace(normalized_path.begin(), normalized_path.end(),
                                 '\\', '/');
            const std::filesystem::path manual_path =
                game::get_data_path() / normalized_path;
            game::println(
                game::PrintOutput::STDERR,
                "[GSC] Missing #insert file '{}'. Download or create the "
                ".gsh file and place it manually at:\n^3  {}",
                insert_path, manual_path.string());
          } catch (...) {
            game::println(
                game::PrintOutput::STDERR,
                "[GSC] Missing #insert file '{}'. Place the .gsh file under "
                "'%LOCALAPPDATA%/boiii/data' using the same relative path.",
                insert_path);
          }
          output += '\n';
        }
        continue;
      }
    }

    // Skip code lines inside false conditional blocks
    if (is_skipping()) {
      output += '\n';
      for (int32_t ci = 0; ci < continuation_count; ci++) {
        output += '\n';
      }
      continue;
    }

    std::string processed = line;

    for (auto &[name, def] : func_defines) {
      auto &[params, body] = def;
      size_t search_pos = 0;
      while ((search_pos = processed.find(name, search_pos)) !=
             std::string::npos) {
        if (search_pos > 0 && (std::isalnum(static_cast<unsigned char>(
                                   processed[search_pos - 1])) != 0 ||
                               processed[search_pos - 1] == '_')) {
          search_pos++;
          continue;
        }
        size_t after_name = search_pos + name.size();
        if (after_name < processed.size() &&
            (std::isalnum(static_cast<unsigned char>(processed[after_name])) !=
                 0 ||
             processed[after_name] == '_')) {
          search_pos++;
          continue;
        }

        if (after_name < processed.size() && processed[after_name] == '(') {
          size_t paren_start = after_name + 1;
          int32_t depth = 1;
          size_t pi = paren_start;
          while (pi < processed.size() && depth > 0) {
            if (processed[pi] == '(') {
              depth++;
            } else if (processed[pi] == ')') {
              depth--;
            }
            if (depth > 0) {
              pi++;
            }
          }
          if (depth == 0) {
            std::string args_str =
                processed.substr(paren_start, pi - paren_start);
            size_t paren_end = pi + 1;

            std::vector<std::string> args;
            int32_t d = 0;
            size_t arg_start = 0;
            for (size_t ai = 0; ai <= args_str.size(); ai++) {
              if (ai == args_str.size() || (args_str[ai] == ',' && d == 0)) {
                std::string arg = args_str.substr(arg_start, ai - arg_start);
                size_t fs = arg.find_first_not_of(" \t");
                size_t ls = arg.find_last_not_of(" \t");
                if (fs != std::string::npos) {
                  args.push_back(arg.substr(fs, ls - fs + 1));
                } else {
                  args.emplace_back("");
                }
                arg_start = ai + 1;
              } else {
                if (args_str[ai] == '(') {
                  d++;
                } else if (args_str[ai] == ')') {
                  d--;
                }
              }
            }

            std::string expanded = body;
            for (size_t pi2 = 0; pi2 < params.size() && pi2 < args.size();
                 pi2++) {
              size_t sp = 0;
              while ((sp = expanded.find(params[pi2], sp)) !=
                     std::string::npos) {
                if (sp > 0 && (std::isalnum(static_cast<unsigned char>(
                                   expanded[sp - 1])) != 0 ||
                               expanded[sp - 1] == '_')) {
                  sp++;
                  continue;
                }
                size_t ep = sp + params[pi2].size();
                if (ep < expanded.size() &&
                    (std::isalnum(static_cast<unsigned char>(expanded[ep])) !=
                         0 ||
                     expanded[ep] == '_')) {
                  sp++;
                  continue;
                }
                expanded.replace(sp, params[pi2].size(), args[pi2]);
                sp += args[pi2].size();
              }
            }

            processed.replace(search_pos, paren_end - search_pos, expanded);
          } else {
            search_pos++;
          }
        } else {
          search_pos++;
        }
      }
    }

    for (auto &[name, value] : defines) {
      size_t search_pos = 0;
      while ((search_pos = processed.find(name, search_pos)) !=
             std::string::npos) {
        if (search_pos > 0 && (std::isalnum(static_cast<unsigned char>(
                                   processed[search_pos - 1])) != 0 ||
                               processed[search_pos - 1] == '_')) {
          search_pos++;
          continue;
        }
        size_t after = search_pos + name.size();
        if (after < processed.size() &&
            (std::isalnum(static_cast<unsigned char>(processed[after])) != 0 ||
             processed[after] == '_')) {
          search_pos++;
          continue;
        }
        processed.replace(search_pos, name.size(), value);
        search_pos += value.size();
      }
    }

    // Built-in macros: __FILE__, __LINE__, __DATE__, __TIME__
    {
      size_t pos = 0;
      std::string file_val = "\"" + filename + "\"";
      while ((pos = processed.find("__FILE__", pos)) != std::string::npos) {
        processed.replace(pos, 8, file_val);
        pos += file_val.size();
      }
      pos = 0;
      std::string line_val = std::to_string(line_number);
      while ((pos = processed.find("__LINE__", pos)) != std::string::npos) {
        processed.replace(pos, 8, line_val);
        pos += line_val.size();
      }
    }

    output += processed;
    output += '\n';
    for (int32_t ci = 0; ci < continuation_count; ci++) {
      output += '\n';
    }
  }

  return output;
}

std::string preprocess(const std::string &source, const std::string &filename,
                       std::unordered_set<std::string> &included_files,
                       std::string &error) {
  define_map defines;
  func_define_map func_defines;

  // __DATE__ / __TIME__
  {
    auto now =
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm lt{};
    localtime_s(&lt, &now);
    char date_buf[32];
    char time_buf[32];
    std::strftime(date_buf, sizeof(date_buf), "%b %d %Y", &lt);
    std::strftime(time_buf, sizeof(time_buf), "%H:%M:%S", &lt);
    defines["__DATE__"] = std::string("\"") + date_buf + "\"";
    defines["__TIME__"] = std::string("\"") + time_buf + "\"";
  }

  defines["SERVER_FRAME"] = ".05";
  defines["CLIENT_FRAME"] = ".016";
  defines["WAIT_SERVER_FRAME"] = "{wait(SERVER_FRAME);}";
  defines["WAIT_CLIENT_FRAME"] = "{wait(CLIENT_FRAME);}";

  defines["VERSION_SHIP"] = "0";
  defines["VERSION_DLC1"] = "1";
  defines["VERSION_DLC2"] = "2";
  defines["VERSION_DLC3"] = "3";
  defines["VERSION_DLC4"] = "4";
  defines["VERSION_TU"] = "5";

  func_defines["REGISTER_SYSTEM"] = {
      {"__sys", "__func_init_preload", "__reqs"},
      "function autoexec __init__sytem__() { "
      "system::register(__sys,__func_init_preload,undefined,__reqs); }"};
  func_defines["REGISTER_SYSTEM_EX"] = {
      {"__sys", "__func_init_preload", "__func_init_postload", "__reqs"},
      "function autoexec __init__sytem__() { "
      "system::register(__sys,__func_init_preload,__func_init_postload,__"
      "reqs);"
      " }"};

  func_defines["IS_TRUE"] = {{"__a"}, "( isdefined( __a ) && __a )"};
  func_defines["DEFAULT"] = {{"__var", "__default"},
                             "if(!isdefined(__var))__var=__default"};
  func_defines["DEFAULT2"] = {{"__var", "__default1", "__default2"},
                              "if(!isdefined(__var))__var=(isdefined(__"
                              "default1)?__default1:__default2)"};
  func_defines["VAL"] = {{"__var", "__default"},
                         "(isdefined(__var)?__var:__default)"};
  func_defines["IS_EQUAL"] = {{"__a", "__b"}, "( __a === __b )"};
  func_defines["SQR"] = {{"__var"}, "( (__var) * (__var) )"};
  func_defines["ARRAY_ADD"] = {
      {"__array", "__item"},
      "if(!isdefined(__array))__array=[]; __array[__array.size]=__item;"};
  func_defines["SPAWNFLAG"] = {
      {"__e", "__f"},
      "(isdefined(__e.spawnflags)&&((__e.spawnflags & __f) == __f))"};
  func_defines["RGB"] = {{"__r", "__g", "__b"}, "(__r/255,__g/255,__b/255)"};
  func_defines["FLAT_ORIGIN"] = {{"__origin"},
                                 "( __origin[0], __origin[1], 0 )"};
  func_defines["FLAT_ANGLES"] = {{"__angles"}, "( 0, __angles[1], 0 )"};

  defines["HORIZONTAL_ALIGN_SUBLEFT"] = "0";
  defines["HORIZONTAL_ALIGN_LEFT"] = "1";
  defines["HORIZONTAL_ALIGN_CENTER"] = "2";
  defines["HORIZONTAL_ALIGN_RIGHT"] = "3";
  defines["HORIZONTAL_ALIGN_FULLSCREEN"] = "4";
  defines["HORIZONTAL_ALIGN_NOSCALE"] = "5";
  defines["HORIZONTAL_ALIGN_TO640"] = "6";
  defines["HORIZONTAL_ALIGN_CENTER_SAFEAREA"] = "7";
  defines["VERTICAL_ALIGN_SUBTOP"] = "0";
  defines["VERTICAL_ALIGN_TOP"] = "1";
  defines["VERTICAL_ALIGN_CENTER"] = "2";
  defines["VERTICAL_ALIGN_BOTTOM"] = "3";
  defines["VERTICAL_ALIGN_FULLSCREEN"] = "4";
  defines["VERTICAL_ALIGN_NOSCALE"] = "5";
  defines["VERTICAL_ALIGN_TO480"] = "6";
  defines["VERTICAL_ALIGN_CENTER_SAFEAREA"] = "7";

  return preprocess_impl(source, filename, included_files, error, defines,
                         func_defines);
}

struct addcommand_callback_entry {
  std::string command_name;
  std::string callback_expr;
  int32_t line;
  int32_t column;
};

std::string to_lower_copy(std::string value) {
  std::ranges::transform(
      value.begin(), value.end(), value.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

std::string quote_gsc_string(const std::string &value) {
  std::string result = "\"";
  result.reserve(value.size() + 2);

  for (const char c : value) {
    switch (c) {
    case '\\':
      result += "\\\\";
      break;
    case '"':
      result += "\\\"";
      break;
    case '\n':
      result += "\\n";
      break;
    case '\r':
      result += "\\r";
      break;
    case '\t':
      result += "\\t";
      break;
    default:
      result += c;
      break;
    }
  }

  result += '"';
  return result;
}

std::string func_ref_to_source(const ast_ptr &node) {
  if (!node || node->type != node_type::n_func_ref) {
    return {};
  }

  if (!node->children.empty() && !node->children[0]->value.empty()) {
    return node->children[0]->value + "::" + node->value;
  }

  return node->value;
}

void collect_addcommand_callbacks(
    const ast_ptr &node,
    std::unordered_map<std::string, addcommand_callback_entry> &entries,
    std::string &error) {
  if (!node || !error.empty()) {
    return;
  }

  if (node->type == node_type::n_expression_stmt && !node->children.empty()) {
    const std::shared_ptr<ast_node> &expr = node->children[0];
    if (expr && expr->type == node_type::n_call && expr->children.size() >= 2) {
      std::string call_name = to_lower_copy(expr->value);
      const bool is_local_call = expr->children[0]->value.empty();
      if (is_local_call && call_name == "addcommand") {
        const std::vector<std::shared_ptr<ast_node>> &args =
            expr->children[1]->children;
        if (args.size() == 2) {
          if (!args[0] || args[0]->type != node_type::n_string) {
            error =
                "addcommand callback form requires a string literal command "
                "name as its first argument";
            return;
          }

          if (!args[1] || args[1]->type != node_type::n_func_ref) {
            error =
                "addcommand callback form requires a function reference like "
                "::callback as its second argument";
            return;
          }

          addcommand_callback_entry entry{
              .command_name = args[0]->value,
              .callback_expr = func_ref_to_source(args[1]),
              .line = expr->line,
              .column = expr->column,
          };

          const std::string entry_key = to_lower_copy(entry.command_name);
          const auto existing = entries.find(entry_key);
          if (existing != entries.end() &&
              existing->second.callback_expr != entry.callback_expr) {
            error = "addcommand callback for '" + entry.command_name +
                    "' conflicts with an earlier callback registration";
            return;
          }

          entries[entry_key] = std::move(entry);
        }
      }
    }
  }

  for (const std::shared_ptr<ast_node> &child : node->children) {
    collect_addcommand_callbacks(child, entries, error);
  }
}

std::string build_addcommand_dispatch_source(
    const std::vector<addcommand_callback_entry> &entries) {
  if (entries.empty()) {
    return {};
  }

  std::string source;
  source += "private function __codex_addcommand_build_args(tokens)\n";
  source += "{\n";
  source += "    args = [];\n";
  source += "    if (!isdefined(tokens))\n";
  source += "    {\n";
  source += "        return args;\n";
  source += "    }\n";
  source += '\n';
  source += "    for (i = 1; i < tokens.size; i++)\n";
  source += "    {\n";
  source += "        args[args.size] = tokens[i];\n";
  source += "    }\n";
  source += '\n';
  source += "    return args;\n";
  source += "}\n";
  source += '\n';
  source += "private function __codex_addcommand_dispatch_loop()\n";
  source += "{\n";
  source += "    for (;;)\n";
  source += "    {\n";
  source += "        handled = false;\n";
  source += '\n';

  for (const auto &entry : entries) {
    source += "        cmd = getcommand(" +
              quote_gsc_string(entry.command_name) + ");\n";
    source += "        if (isdefined(cmd) && cmd != \"\")\n";
    source += "        {\n";
    source += "            tokens = strtok(cmd, \" \");\n";
    source += "            args = __codex_addcommand_build_args(tokens);\n";
    source += "            " + entry.callback_expr + "(args);\n";
    source += "            handled = true;\n";
    source += "        }\n";
    source += '\n';
  }

  source += "        if (!handled)\n";
  source += "        {\n";
  source += "            wait 0.05;\n";
  source += "        }\n";
  source += "    }\n";
  source += "}\n";
  source += '\n';
  source +=
      "autoexec private function __codex_addcommand_dispatch_bootstrap()\n";
  source += "{\n";
  source += "    thread __codex_addcommand_dispatch_loop();\n";
  source += "}\n";

  return source;
}

bool append_generated_addcommand_dispatch(const ast_ptr &root,
                                          const std::string &filename,
                                          std::string &error) {
  std::unordered_map<std::string, addcommand_callback_entry> entry_map;
  collect_addcommand_callbacks(root, entry_map, error);
  if (!error.empty() || entry_map.empty()) {
    return error.empty();
  }

  std::vector<addcommand_callback_entry> entries;
  entries.reserve(entry_map.size());
  for (const auto &[_, entry] : entry_map) {
    entries.push_back(entry);
  }

  std::sort(entries.begin(), entries.end(),
            [](const addcommand_callback_entry &lhs,
               const addcommand_callback_entry &rhs) {
              return lhs.command_name < rhs.command_name;
            });

  const std::string generated_source =
      build_addcommand_dispatch_source(entries);
  if (generated_source.empty()) {
    return true;
  }

  const lexer_result generated_lex = tokenize(generated_source);
  if (!generated_lex.success) {
    error = "internal addcommand callback generation failed while tokenizing "
            "for '" +
            filename + "': " + generated_lex.error;
    return false;
  }

  const parse_result generated_parse = parse(generated_lex.tokens);
  if (!generated_parse.success) {
    error =
        "internal addcommand callback generation failed while parsing for '" +
        filename + "': " + generated_parse.error;
    return false;
  }

  if (!generated_parse.root) {
    error = "internal addcommand callback generation produced an empty script "
            "for '" +
            filename + "'";
    return false;
  }

  for (const auto &child : generated_parse.root->children) {
    root->children.push_back(child);
  }

  return true;
}
} // namespace

compile_result compile(game::scr::scriptInstance_t inst,
                       const std::string &source, const std::string &filename) {
  compile_result result{};

  // Step 0: Preprocess (#define, #insert)
  std::unordered_set<std::string> included_files;
  std::string preprocess_error;
  std::string preprocessed =
      preprocess(source, filename, included_files, preprocess_error);
  if (!preprocess_error.empty()) {
    result.errors.push_back({.message = preprocess_error,
                             .file = filename,
                             .line = 0,
                             .column = 0});
    return result;
  }

  // Step 1: Tokenize
  const lexer_result lex_result = tokenize(preprocessed);
  if (!lex_result.success) {
    result.errors.push_back({.message = lex_result.error,
                             .file = filename,
                             .line = lex_result.error_line,
                             .column = lex_result.error_column});
    return result;
  }

  // Step 2: Parse
  const parse_result parse_res = parse(lex_result.tokens);
  if (!parse_res.success) {
    result.errors.push_back({.message = parse_res.error,
                             .file = filename,
                             .line = parse_res.error_line,
                             .column = parse_res.error_column});
    return result;
  }

  std::string addcommand_error;
  if (!append_generated_addcommand_dispatch(parse_res.root, filename,
                                            addcommand_error)) {
    result.errors.push_back({.message = addcommand_error,
                             .file = filename,
                             .line = 0,
                             .column = 0});
    return result;
  }

  // Step 3: Emit bytecode
  emitter_result emit_result = emit(inst, parse_res.root, filename);
  if (!emit_result.success) {
    result.errors.push_back({.message = emit_result.error,
                             .file = filename,
                             .line = emit_result.error_line,
                             .column = emit_result.error_column});
    return result;
  }

  result.success = true;
  result.bytecode = std::move(emit_result.data);
  result.gdb = std::move(emit_result.gdb);
  for (const gsc::hash_name_pair &hn : emit_result.hash_names) {
    result.hash_names.push_back({.hash = hn.hash,
                                 .name = hn.name,
                                 .line = hn.line,
                                 .params = hn.params});
  }
  result.replacefuncs = std::move(emit_result.replacefuncs);
  return result;
}
} // namespace compiler
} // namespace gsc
