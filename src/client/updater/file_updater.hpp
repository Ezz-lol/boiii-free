#pragma once

#include "progress_listener.hpp"

namespace updater {
class file_updater {
public:
  file_updater(progress_listener &listener, std::filesystem::path base,
               std::filesystem::path process_file);

  void run() const;

  /// Writes the data files this executable was built with, without using the
  /// network. Files that BOIII didn't install itself are left alone.
  void install_embedded_files() const;

  [[nodiscard]] std::vector<file_info>
  get_outdated_files(const std::vector<file_info> &files) const;

  void update_host_binary(const std::vector<file_info> &outdated_files) const;
  void update_files(const std::vector<file_info> &outdated_files) const;

private:
  progress_listener &listener_;

  std::filesystem::path base_;
  std::filesystem::path process_file_;
  std::filesystem::path dead_process_file_;

  void update_file(const file_info &file) const;
  void write_data_file(const file_info &file, const std::string &data) const;

  [[nodiscard]] bool is_outdated_file(const file_info &file) const;
  [[nodiscard]] std::filesystem::path
  get_drive_filename(const file_info &file) const;

  void prepare_process_file() const;
  [[nodiscard]] bool move_current_process_file() const;
  void restore_current_process_file() const;
  void delete_old_process_file() const;

  void cleanup_directories(const std::vector<file_info> &files) const;
  void cleanup_root_directory(const std::vector<file_info> &files) const;
  void cleanup_data_directory(const std::vector<file_info> &files) const;
  void remove_retired_files(const std::vector<file_info> &files) const;

  [[nodiscard]] std::filesystem::path get_installed_list_file() const;
  [[nodiscard]] std::string
  make_installed_list(const std::vector<file_info> &files) const;

  void create_config_file_if_not_exists() const; // ugly fix for t7x ext.dll
};
} // namespace updater
