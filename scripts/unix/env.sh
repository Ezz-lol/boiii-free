#!/bin/bash

fmt_version() {
	local result
	result=""

	if [ "$#" -gt 0 ]; then
		result="$1"
		if [ "$#" -gt 1 ]; then
			result="${result}.${2}"
			if [ "$#" -gt 2 ]; then
				result="${result}.${3}"
			fi
		fi
	fi

	echo "$result"

}

bash_version_major() {
	echo "${BASH_VERSINFO[0]}"
}

bash_version_minor() {
	echo "${BASH_VERSINFO[1]}"
}

ensure_minimum_bash_version() {
	local major
	local minor

	major="$1"
	minor="$2"

	local curr_major
	curr_major="$(bash_version_major)"
	local curr_minor
	curr_minor="$(bash_version_minor)"

	local failed=0
	if [ "$curr_major" -lt "$major" ]; then
		failed=1
	elif [ "$curr_major" -eq "$major" ] && [ "$curr_minor" -lt "$minor" ]; then
		failed=1
	fi

	if [ "$failed" -eq 1 ]; then
		echo "Error: This script requires Bash version $(fmt_version "$major" "$minor") or higher." >&2
		echo "Your current version is: $(fmt_version "$curr_major" "$curr_minor")" >&2
		exit 1
	fi
}

# Portable replacement for `readlink -f`.
#
# Canonicalizes the given path by recursively following every symlink in
# every component. Matches GNU `readlink -f` semantics:
#
#   * relative input is relative to the value of the $PWD environment variable
#   * `.` and `..` are collapsed; `..` never escapes `/`
#   * redundant and trailing slashes are removed
#   * every component except the last must exist - the last may be missing
#   * symlink loops are detected (limited to 40)
#
# Usage: readlink_recursive <path>
# Prints the canonical absolute path on stdout; returns 1 on error.
readlink_recursive() {
	local path="${1:-}"
	local max_symlinks=40
	local symlink_count=0

	if [ -z "$path" ]; then
		echo "Error: No path provided to readlink_recursive." >&2
		return 1
	fi

	# Anchor to an absolute path
	if [[ "$path" != /* ]]; then
		path="${PWD}/${path}"
	fi

	local -a stack=()
	local remaining="$path"
	local component
	local cur_path
	local link_target
	local top
	local seg

	while [ -n "$remaining" ]; do
		# Strip leading slashes (handles `//foo`, `///foo`, etc.).
		# The nested expansion takes the longest prefix of non-slash
		# characters (the first component) and strips everything before it.
		remaining="${remaining#"${remaining%%[!/]*}"}"

		if [ -z "$remaining" ]; then
			break
		fi

		# Extract the first component
		if [[ "$remaining" == */* ]]; then
			component="${remaining%%/*}"
			remaining="${remaining#*/}"
		else
			component="$remaining"
			remaining=""
		fi

		case "$component" in
		'' | .)
			# Empty or current-dir component: skip
			continue
			;;
		..)
			# Parent-dir component: pop one resolved segment.
			# Popping an empty stack stays at `/`.
			if [ "${#stack[@]}" -gt 0 ]; then
				top=$((${#stack[@]} - 1))
				unset "stack[$top]"
			fi
			continue
			;;
		esac

		# Build the current absolute path from the resolved stack plus
		# the component under consideration.
		cur_path=""
		if [ "${#stack[@]}" -gt 0 ]; then
			for seg in "${stack[@]}"; do
				cur_path+="/$seg"
			done
		fi
		cur_path+="/$component"

		# Is it a symlink?
		if [ -L "$cur_path" ]; then
			symlink_count=$((symlink_count + 1))
			if [ "$symlink_count" -gt "$max_symlinks" ]; then
				echo "Error: Too many symlinks while resolving '$1'." >&2
				return 1
			fi

			if ! link_target="$(readlink "$cur_path")"; then
				echo "Error: Failed to read symlink '$cur_path'." >&2
				return 1
			fi

			if [[ "$link_target" == /* ]]; then
				# Absolute target: reset the resolved stack.
				stack=()
				if [ -n "$remaining" ]; then
					remaining="${link_target}/${remaining}"
				else
					remaining="$link_target"
				fi
			else
				# Relative target: keep the current parent (already on
				# the stack) and prepend the relative target.
				if [ -n "$remaining" ]; then
					remaining="${link_target}/${remaining}"
				else
					remaining="$link_target"
				fi
			fi
			continue
		fi

		# Non-symlink component. If there is more to process, this
		# component is not the last, so it must exist.
		if [ -n "$remaining" ] && ! [ -e "$cur_path" ]; then
			echo "Error: Path component '$cur_path' does not exist." >&2
			return 1
		fi

		stack+=("$component")
	done

	if [ "${#stack[@]}" -eq 0 ]; then
		echo "/"
	else
		printf '/%s' "${stack[@]}"
		printf '\n'
	fi
}

have_application() {
	command -v "$1" >/dev/null 2>&1
}

is_gnu() {
	local application="$1"

	if [ -n "$application" ] && have_application "$application"; then
		local version_output
		version_output="$("$application" --version 2>&1 || true)"
		version_output="$(to_lowercase "$version_output")"
		if [[ "$version_output" == *"gnu"* ]] || [[ "$version_output" == *"free software foundation"* ]]; then
			return 0
		fi
	fi

	return 1
}

normalize_path() {
	local file_path
	file_path=""

	if [ "$#" -gt 0 ]; then
		file_path="$1"
	else
		file_path="$(cat -)"
	fi

	if [ -z "$file_path" ]; then
		echo "Error: No file path provided to normalize_path." >&2
		return 1
	fi

	if [ -L "$file_path" ]; then
		file_path="$(readlink_recursive "$file_path")"
	fi

	# Fix Git Bash path translation bug where C:/ gets converted to //c/
	if [[ "$file_path" == //* ]]; then
		file_path="/${file_path:2}"
	fi

	# Select best available means of successful canonicalization of non-existent path
	if (have_application "realpath" && is_gnu "realpath") || [[ "$(realpath --help 2>&1)" == *'canonicalize-missing'* ]]; then
		realpath --canonicalize-missing "$file_path"
	elif have_application "grealpath" && is_gnu "grealpath"; then
		grealpath --canonicalize-missing "$file_path"
	else
		readlink_recursive "$file_path"
	fi
}

ext() {
	local file_path
	file_path=""

	if [ "$#" -gt 0 ]; then
		file_path="$1"
	else
		file_path="$(cat -)"
	fi

	if [ -z "$file_path" ]; then
		echo "Error: No file path provided to ext." >&2
		return 1
	fi

	local result
	result="${file_path##*.}"

	if [[ "$result" != "$file_path" ]]; then
		echo "$result"
	fi
}

# shellcheck disable=SC2120
to_lowercase() {
	local input_str
	input_str=""

	if [ "$#" -gt 0 ]; then
		input_str="$1"
	else
		input_str="$(cat -)"
	fi

	echo "${input_str,,}"
}

# Returns the absolute path of the directory containing this script
script_dir() {
	normalize_path "$(dirname "$0")"
}

path_in_tree_by_name() {
	local input_path
	input_path="$(normalize_path "$1")"

	local dir_name
	dir_name="$2"

	if [ -z "$input_path" ]; then
		echo "Error: No input path provided to path_in_tree_by_name." >&2
		return 1
	fi

	if [ -z "$dir_name" ]; then
		echo "Error: No directory name provided to path_in_tree_by_name." >&2
		return 1
	fi

	local PATH_PARTS
	PATH_PARTS=()
	IFS='/' read -ra PATH_PARTS <<<"$input_path"

	for part in "${PATH_PARTS[@]}"; do
		if [[ "$part" == "$dir_name" ]]; then
			return 0
		fi
	done

	return 1
}

path_remove_tree_by_name() {
	local input_path
	input_path="$(normalize_path "$1")"

	local dir_name
	dir_name="$2"

	if [ -z "$input_path" ]; then
		echo "Error: No input path provided to path_remove_tree_by_name." >&2
		return 1
	fi

	if [ -z "$dir_name" ]; then
		echo "Error: No directory name provided to path_remove_tree_by_name." >&2
		return 1
	fi

	local PATH_PARTS
	PATH_PARTS=()
	IFS='/' read -ra PATH_PARTS <<<"$input_path"

	local out_path
	out_path="/"

	for part in "${PATH_PARTS[@]}"; do
		if [ -n "$part" ]; then
			if [[ "$part" == "$dir_name" ]]; then
				break
			fi
			out_path="${out_path%/}/${part}"
		fi
	done
	normalize_path "$out_path"
}

# Verifies required CLI tools are installed
MIN_BASH_MAJOR_VERSION=4
MIN_BASH_MINOR_VERSION=0
check_dependencies() {
	# Bash 4.0 minimum, as we require declarative arrays and string case conversion expansions ("${s,,}" or "{s^^}")
	ensure_minimum_bash_version "$MIN_BASH_MAJOR_VERSION" "$MIN_BASH_MINOR_VERSION"
	local -a deps=("git")
	while [ "$#" -gt 0 ]; do
		deps+=("$1")
		shift
	done

	for tool in "${deps[@]}"; do
		if ! command -v "$tool" &>/dev/null; then
			echo "Error: Required dependency '$tool' is not installed or not in PATH." >&2
			exit 1
		fi
	done
}

num_threads() {
	getconf NPROCESSORS_ONLN 2>/dev/null ||
		sysctl -n hw.ncpu 2>/dev/null ||
		nproc 2>/dev/null ||
		getconf _NPROCESSORS_ONLN 2>/dev/null ||
		echo 1
}

chdir() {
	local path="$1"
	shift

	local -a args
	args=()
	while [ "$#" -gt 0 ]; do
		args+=("$1")
		shift
	done

	local init_pwd
	init_pwd="$(pwd)" || return 1

	if ! cd "$path"; then
		return 1
	fi

	local return_code=0

	if [ "${#args[@]}" -gt 0 ]; then
		"${args[@]}" || return_code=$?
	fi

	cd "$init_pwd" >/dev/null 2>&1 || true

	return "$return_code"
}
