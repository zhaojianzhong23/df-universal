#!/usr/bin/env bash
# verify-ko.sh — ko 一致性与占位检测
#
# 为什么需要：仓库里 8 个 KMI 的 ko 可能是同一个文件复制 8 份（占位）。
# 这种包能装、能过「文件存在」检查，但除 1 个 KMI 外全部 insmod 失败。
# 本脚本用 sha256 唯一性 + vermagic 对齐 + profile 表完整性把这类包拦下来。
#
# 用法：
#   scripts/verify-ko.sh              # 报告模式，永不失败（PR / debug）
#   scripts/verify-ko.sh --strict     # 任一硬性检查不过即 exit 1（release）
#   scripts/verify-ko.sh --sums       # 额外输出 SHA256SUMS 行
#
# 可用环境变量覆盖目录：LOADER_DIR / UNIV_DIR
set -uo pipefail

MODE=report
SUMS=0
for arg in "$@"; do
  case "$arg" in
    --strict) MODE=strict ;;
    --sums)   SUMS=1 ;;
    -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
    *) echo "未知参数: $arg" >&2; exit 2 ;;
  esac
done

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LOADER_DIR="${LOADER_DIR:-$ROOT/app/src/main/jni/ko}"
UNIV_DIR="${UNIV_DIR:-$ROOT/app/src/main/assets/ko}"

KMIS=(android12-5.10 android13-5.10 android13-5.15 android14-5.15 android14-6.1 android15-6.6 android16-6.12 android17-6.18)

# universal ko 里必须存在的 5 家身份；少一个 = profile 表被裁，切换会失败
PKGS=(
  "me.weishu.kernelsu|KernelSU"
  "com.rifsxd.ksunext|KernelSU-Next"
  "com.resukisu.resukisu|BakaSU"
  "com.sukisu.ultra|SukiSU"
  "me.yuki.fina|FinaSU"
)

fails=0
pass=0
err() { echo "::error::$*"; fails=$((fails + 1)); }
ok()  { pass=$((pass + 1)); }
sha() { sha256sum "$1" | cut -d' ' -f1; }
vmg() { grep -a -o 'vermagic=[^ ]*' "$1" 2>/dev/null | head -n1 | cut -d= -f2-; }

for d in "$LOADER_DIR" "$UNIV_DIR"; do
  if [ ! -d "$d" ]; then
    echo "::error::目录不存在: ${d#$ROOT/}"
    exit 1
  fi
done

declare -A seen_loader=() seen_univ=()

for kmi in "${KMIS[@]}"; do
  rel="${kmi#*-}"    # android15-6.6 -> 6.6
  api="${kmi%%-*}"   # android15-6.6 -> android15

  for fam in loader univ; do
    if [ "$fam" = loader ]; then
      ko="$LOADER_DIR/dfroot-${kmi}.ko"; label="loader"
    else
      ko="$UNIV_DIR/ksu-universal-${kmi}.ko"; label="universal"
    fi

    if [ ! -s "$ko" ]; then
      err "缺少或为空: ${ko#$ROOT/}（$kmi / $label）"
      continue
    fi

    h="$(sha "$ko")"
    if [ "$fam" = loader ]; then
      prev="${seen_loader[$h]:-}"
      if [ -n "$prev" ]; then
        err "占位 ko: dfroot-${kmi}.ko 与 dfroot-${prev}.ko 是同一文件（sha256 $h）"
      else
        seen_loader[$h]="$kmi"
      fi
    else
      prev="${seen_univ[$h]:-}"
      if [ -n "$prev" ]; then
        err "占位 ko: ksu-universal-${kmi}.ko 与 ksu-universal-${prev}.ko 是同一文件（sha256 $h）"
      else
        seen_univ[$h]="$kmi"
      fi
    fi

    vm="$(vmg "$ko")"
    if [ -z "$vm" ]; then
      err "无 vermagic 段: ${ko#$ROOT/}"
    else
      case "$vm" in
        "$rel".*) ok ;;
        *) err "vermagic 不符: ${ko#$ROOT/} 报 $vm，$kmi 期望 ${rel}.x" ;;
      esac
      case "$vm" in
        *"$api"*) ok ;;
        *) err "vermagic 缺代号: ${ko#$ROOT/} 报 $vm，$kmi 期望含 $api" ;;
      esac
    fi
  done
done

# universal ko 的 profile 表完整性
for kmi in "${KMIS[@]}"; do
  ko="$UNIV_DIR/ksu-universal-${kmi}.ko"
  [ -s "$ko" ] || continue
  for entry in "${PKGS[@]}"; do
    pkg="${entry%%|*}"; name="${entry##*|}"
    grep -aq "$pkg" "$ko" || err "$(basename "$ko") 缺 profile: $name（$pkg）"
  done
done

if [ "$SUMS" = 1 ]; then
  echo "--- SHA256SUMS ---"
  ( cd "$ROOT" && sha256sum app/src/main/jni/ko/*.ko app/src/main/assets/ko/*.ko )
fi

echo "--- 通过 $pass 项，失败 $fails 项（模式: $MODE）---"

if [ "$fails" -gt 0 ]; then
  if [ "$MODE" = strict ]; then
    echo "::error::校验未通过（$fails 项），拒绝继续"
    exit 1
  fi
  echo "::warning::$fails 项未通过：debug 允许继续，release 会被拦下"
fi
exit 0
