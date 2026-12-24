#!/usr/bin/env bash
# Use the historical source locally without editing the working xv6 tree.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
root=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/base"
git archive d9401a6:xv6-riscv | tar -xf - -C "$tmp/base"
(
  cd "$tmp/base"
  git init -q
  git apply -R Subhan-242731-X1-X2.patch
  rm Subhan-242731-X1-X2.patch
  git add -f .
  test "$(git write-tree)" = 97ab8cb9854abce022f66c8b52eb45acea0e855e
)
for patch in "$root"/xv6-riscv/submission-patches/X[78]*.patch; do
  name=$(basename "$patch")
  echo "Checking $name"
  cp -a "$tmp/base" "$tmp/$name"
  (
    cd "$tmp/$name"
    git update-index --refresh
    git apply --check --index "$patch"
    git apply --index --whitespace=error "$patch"
    case "$name" in
      X7_Subhan*) tests=(weighttest);;
      X7_Jawad*) tests=(tracetest);;
      X7_Ahmad*) tests=(memtest);;
      X8_*) tests=(weighttest memtest tracetest)
        while IFS= read -r f; do
          cmp "$f" "$root/xv6-riscv/$f"
        done < <(git ls-files -- Makefile kernel user mkfs);;
    esac
    perl user/usys.pl > "$tmp/stubs.S"
    for test in "${tests[@]}"; do
      case "$test" in
        weighttest) call=setprocweight;;
        memtest) call=setmemlimit;;
        tracetest) call=settrace;;
      esac
      grep -q "SYS_$call" "$tmp/stubs.S"
      grep -q "SYS_$call" kernel/syscall.c
      grep -q "sys_$call" kernel/sysproc.c
      test -s "user/$test.c"
    done
    if [[ ${1:-} == --boot ]]; then
      make -j2 CPUS=1 kernel/kernel fs.img
      python3 "$root/tools/xv6-console.py" "${tests[@]}"
    fi
    echo "PASS $name"
  )
done
