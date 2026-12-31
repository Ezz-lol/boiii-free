#!/usr/bin/env bash

ROOT="$(cd "$(dirname "$0")" && pwd)"
TASK="${1:-}"
INTERACTIVE=0
[ -z "$TASK" ] && INTERACTIVE=1

case "$(uname -s)" in
MINGW* | MSYS* | CYGWIN*)
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$ROOT/build.ps1")" "$@"
	exit $?
	;;
esac

if [ -t 1 ]; then
	C_RESET=$'\e[0m'
	C_DIM=$'\e[90m'
	C_CYAN=$'\e[36m'
	C_GREEN=$'\e[32m'
	C_YELLOW=$'\e[33m'
	C_RED=$'\e[31m'
	C_WHITE=$'\e[97m'
else
	C_RESET="" C_DIM="" C_CYAN="" C_GREEN="" C_YELLOW="" C_RED="" C_WHITE=""
fi

step() { printf '\n %s>%s %s%s%s\n' "$C_CYAN" "$C_RESET" "$C_WHITE" "$1" "$C_RESET"; }
ok() { printf '   %sok%s    %s\n' "$C_GREEN" "$C_RESET" "$1"; }
warn() { printf '   %swarn%s  %s\n' "$C_YELLOW" "$C_RESET" "$1"; }
fail() {
	printf '\n   %serror%s %s%s%s\n' "$C_RED" "$C_RESET" "$C_WHITE" "$1" "$C_RESET"
	shift
	for line in "$@"; do printf '         %s\n' "$line"; done
	return 1
}

finish() {
	local code=$1
	echo
	if [ "$code" -eq 0 ]; then
		printf '   %sdone in %dm %02ds%s\n' "$C_DIM" $((SECONDS / 60)) $((SECONDS % 60)) "$C_RESET"
	else
		printf '   %sBuild failed%s\n' "$C_RED" "$C_RESET"
	fi
	if [ "$INTERACTIVE" -eq 1 ]; then
		if [ "$code" -eq 0 ] && [ -n "$RESULT_DIR" ] && command -v xdg-open >/dev/null 2>&1; then
			printf '\n   %s[%sO%s]%s open folder   %s[%sany other key%s]%s close ' "$C_DIM" "$C_CYAN" "$C_DIM" "$C_RESET" "$C_DIM" "$C_CYAN" "$C_DIM" "$C_RESET"
			read -r -n 1 key
			echo
			case "$key" in
			o | O) xdg-open "$RESULT_DIR" >/dev/null 2>&1 & ;;
			esac
		else
			printf '\n   %spress enter to close%s' "$C_DIM" "$C_RESET"
			read -r _
		fi
	fi
	exit "$code"
}

banner() {
	clear
	printf '\n'
	printf '%s   ____   ___  ___ ___ ___ \n' "$C_CYAN"
	printf '  | __ ) / _ \\|_ _|_ _|_ _|\n'
	printf '  |  _ \\| | | || | | | | | \n'
	printf '  | |_) | |_| || | | | | | \n'
	printf '%s  |____/ \\___/|___|___|___|%s\n\n' "$C_WHITE" "$C_RESET"
	local branch commit
	branch="$(git -C "$ROOT" rev-parse --abbrev-ref HEAD 2>/dev/null)"
	commit="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null)"
	[ -n "$branch" ] && printf '  %sbranch%s %s  %s@ %s%s\n' "$C_DIM" "$C_RESET" "$branch" "$C_DIM" "$commit" "$C_RESET"
}

menu() {
	printf '\n'
	item() { printf '   %s[%s%s%s]%s %s%-34s%s%s%s\n' "$C_DIM" "$C_CYAN" "$1" "$C_DIM" "$C_RESET" "$C_WHITE" "$2" "$C_RESET" "$C_DIM$3" "$C_RESET"; }
	item 1 "Build Release" "docker, cross-compile"
	item 2 "Build Debug" "docker, cross-compile"
	item 3 "Update submodules only" ""
	item 4 "Clean build output" ""
	item Q "Quit" ""
	printf '\n'
	while true; do
		printf '   %schoice:%s ' "$C_CYAN" "$C_RESET"
		read -r -n 1 key
		echo
		case "$key" in
		1) TASK=release ;;
		2) TASK=debug ;;
		3) TASK=deps ;;
		4) TASK=clean ;;
		q | Q) exit 0 ;;
		*) continue ;;
		esac
		break
	done
}

check_git() {
	step "Checking git"
	command -v git >/dev/null 2>&1 || fail "Git is not installed." "Install git with your package manager and try again." || return 1
	[ -e "$ROOT/.git" ] || fail "This folder is not a git clone." \
		"Downloading the repository as a ZIP does not include the dependencies." \
		"Clone it instead:  git clone --recursive https://github.com/Ezz-lol/boiii-free.git" || return 1
	ok "$(git --version)"
}

update_submodules() {
	step "Fetching submodules"
	git -C "$ROOT" submodule sync --recursive >/dev/null
	local attempt missing
	for attempt in 1 2 3; do
		if [ "$attempt" -eq 1 ]; then
			git -C "$ROOT" -c core.longpaths=true submodule update --init --recursive --jobs 8 --depth 1
		else
			git -C "$ROOT" -c core.longpaths=true submodule update --init --recursive --jobs 8
		fi
		local code=$?
		missing="$(git -C "$ROOT" submodule status --recursive | grep '^-')"
		if [ "$code" -eq 0 ] && [ -z "$missing" ]; then
			ok "$(git -C "$ROOT" submodule status --recursive | wc -l | tr -d ' ') submodules ready"
			return 0
		fi
		[ "$attempt" -lt 3 ] && warn "retrying ($attempt/3)"
	done
	fail "Some submodules could not be downloaded." "$missing"
}

find_docker() {
	step "Looking for a container engine"
	if command -v nerdctl >/dev/null 2>&1; then
		DOCKER=nerdctl
	elif command -v docker >/dev/null 2>&1; then
		DOCKER=docker
	else
		fail "No container engine found." "Install docker (or nerdctl with containerd) and try again." \
			"The image provides the cross-compiler, premake, ninja and the Windows SDK."
		return 1
	fi
	ok "$($DOCKER --version | head -n 1)"
}

docker_build() {
	local service=$1 config=$2
	check_git && update_submodules && find_docker || return 1
	step "Compiling $config in the build container"
	(cd "$ROOT" && "$DOCKER" compose run --rm --build "$service") ||
		fail "Compilation failed." "Scroll up to the first 'error:' line to see what went wrong." || return 1
	local exe
	exe="$(find "$ROOT/build/bin" -name boiii.exe -path "*$config*" 2>/dev/null | head -n 1)"
	[ -z "$exe" ] && exe="$(find "$ROOT/build" -name boiii.exe 2>/dev/null | head -n 1)"
	[ -n "$exe" ] || fail "Build finished but boiii.exe was not found under build/." || return 1
	printf '\n   %sBuild succeeded%s\n   %s%s%s\n' "$C_GREEN" "$C_RESET" "$C_WHITE" "$exe" "$C_RESET"
	RESULT_DIR="$(dirname "$exe")"
}

clean() {
	step "Cleaning build output"
	if [ -d "$ROOT/build" ]; then
		rm -rf "$ROOT/build" && ok "removed build/"
	else
		ok "nothing to clean"
	fi
}

SECONDS=0
RESULT_DIR=""
if [ "$INTERACTIVE" -eq 1 ]; then
	banner
	menu
fi

case "$TASK" in
release) docker_build release Release ;;
debug) docker_build debug Debug ;;
deps) check_git && update_submodules ;;
clean) clean ;;
*)
	fail "Unknown option '$TASK'." "Use: release, debug, deps or clean."
	;;
esac
finish $?
