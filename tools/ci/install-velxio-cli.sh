#!/usr/bin/env bash
# 在 CI（Linux x64）上安装固定版本的 velxio-cli，并校验 SHA-256。
#
# 升级：把 VERSION 改成新版本，SHA256 换成该版本发布页 SHA256SUMS 文件里
# velxio-cli_<版本>_Linux_64bit 那一行的值。
# 发布页：https://github.com/velxio/velxio-cli/releases
set -euo pipefail

VERSION="v0.2.4"
SHA256="462f014a6e60e502d020c14562ed84d973dd25ce97e2f40e2177814e7cd50f64"

dest="${1:-$HOME/.velxio/bin}"
mkdir -p "$dest"
url="https://github.com/velxio/velxio-cli/releases/download/${VERSION}/velxio-cli_${VERSION}_Linux_64bit"

curl -fsSL --retry 3 --retry-delay 2 -o "$dest/velxio-cli" "$url"
echo "${SHA256}  $dest/velxio-cli" | sha256sum -c -
chmod +x "$dest/velxio-cli"

if [ -n "${GITHUB_PATH:-}" ]; then
  echo "$dest" >> "$GITHUB_PATH"
fi
"$dest/velxio-cli" version
