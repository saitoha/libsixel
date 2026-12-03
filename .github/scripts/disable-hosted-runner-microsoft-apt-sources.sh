#!/usr/bin/env bash
# Prepare hosted-runner apt sources for deterministic Ubuntu package installs.

set -euo pipefail

# Select a mirror that serves the runner's native package architecture.
archive_mode=${1:-primary}
archive_pattern='http://((azure\.)?archive|security|ports)\.ubuntu\.com/'
fallback_url=
if test "$archive_mode" = fallback; then
  case "$(dpkg --print-architecture)" in
    amd64)
      archive_pattern='https?://(archive|security)\.ubuntu\.com/ubuntu'
      fallback_url=https://azure.archive.ubuntu.com/ubuntu
      ;;
    arm64)
      archive_pattern='https?://ports\.ubuntu\.com/ubuntu-ports'
      fallback_url=https://mirrors.mit.edu/ubuntu-ports
      ;;
    *) exit 0 ;;
  esac
fi

source_files=()
ubuntu_source_files=()

while IFS= read -r source_file; do
  source_files+=("$source_file")
done < <(
  sudo grep -rlE --exclude='*.disabled' \
    'packages\.microsoft\.com|dl\.google\.com/linux/chrome' \
    /etc/apt/sources.list /etc/apt/sources.list.d 2>/dev/null || true
)

for source_file in "${source_files[@]}"; do
  if [ -f "$source_file" ]; then
    echo "Disabling unused hosted-runner apt source: $source_file"
    sudo mv "$source_file" "$source_file.disabled"
  fi
done

while IFS= read -r source_file; do
  ubuntu_source_files+=("$source_file")
done < <(
  sudo grep -rlE --exclude='*.disabled' "$archive_pattern" \
    /etc/apt/apt-mirrors.txt /etc/apt/sources.list \
    /etc/apt/sources.list.d 2>/dev/null || true
)

for source_file in "${ubuntu_source_files[@]}"; do
  if [ -f "$source_file" ]; then
    if test -n "$fallback_url"; then
      # Preserve the suite, components, signing key and mirror metadata.
      echo "Switching hosted-runner Ubuntu apt source to $fallback_url: $source_file"
      sudo sed -i -E "s#$archive_pattern#$fallback_url#g" "$source_file"
      continue
    fi
    echo "Switching hosted-runner Ubuntu apt source to HTTPS: $source_file"
    sudo sed -i \
      -e 's#http://azure\.archive\.ubuntu\.com/ubuntu#https://archive.ubuntu.com/ubuntu#g' \
      -e 's#http://archive\.ubuntu\.com/ubuntu#https://archive.ubuntu.com/ubuntu#g' \
      -e 's#http://security\.ubuntu\.com/ubuntu#https://security.ubuntu.com/ubuntu#g' \
      -e 's#http://ports\.ubuntu\.com/ubuntu-ports#https://ports.ubuntu.com/ubuntu-ports#g' \
      "$source_file"
  fi
done
