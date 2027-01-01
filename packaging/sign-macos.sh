#!/bin/bash
# Sign inside out. Keep identifiers independent of build paths and versions.
set -euo pipefail
app=$1
bundle=org.cirnobox.riox
[[ $(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$app/Contents/Info.plist") == "$bundle" ]]
team=${RIOX_MAC_TEAM:-}
if [[ $team == adhoc ]]; then
  echo '警告：临时签名更新后可能需要重新授权。' >&2
  opts=(--sign -)
else
  if [[ -z $team && -d "$HOME/Applications/Riox.app" ]]; then
    team=$(codesign -dv "$HOME/Applications/Riox.app" 2>&1 | sed -n 's/^TeamIdentifier=\([A-Z0-9]\{10\}\)$/\1/p' || true)
  fi
  [[ -z $team || $team =~ ^[A-Z0-9]{10}$ ]] || { echo '无效的 RIOX_MAC_TEAM' >&2; exit 1; }
  ids=$(security find-identity -v -p codesigning | awk -v team="$team" '
    /"Developer ID Application: / && (!team || index($0, "(" team ")\"")) {print $2}' | sort -u)
  if [[ ! $ids =~ ^[0-9A-Fa-f]{40}$ ]]; then
    echo '无法唯一确定 Developer ID Application 证书。请检查钥匙串和 RIOX_MAC_TEAM。仅本地测试可显式指定 RIOX_MAC_TEAM=adhoc。' >&2
    exit 1
  fi
  opts=(--sign "$ids" --options runtime --timestamp)
fi
for helper in srvxd rioxd RioxDock; do
  codesign --force "${opts[@]}" --identifier "$bundle.$helper" "$app/Contents/Helpers/$helper"
done
codesign --force "${opts[@]}" "$app"
codesign --verify --strict --deep "$app"
