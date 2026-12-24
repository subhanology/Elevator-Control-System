# X9 verification record

These replacements use a single clean xv6 source tree reconstructed from project history. Each X7 is independent. X8 includes all three system calls and their tests. Never stack X7 files or apply X8 to a kernel that already includes the changes.

Run `bash tools/verify-xv6.sh` at the Elevator project root for patch and source checks. The script exports the historical Subhan tree from d9401a6, reverses the original weight patch, removes the old patch file and checks the reconstructed Git tree ID before applying anything. It uses isolated temporary copies. A file-mode warning about the original usys.pl is harmless if the tree check passes. The Makefile calls Perl explicitly.

For the actual lab run use a full Git clone with GNU make, bc, Perl, Python 3, RISC-V GCC and QEMU 7.2 or newer. Run `set -o pipefail` then `bash tools/verify-xv6.sh --boot 2>&1 | tee "$HOME/xv6-boot.log"`. This builds and boots each variant using one hart. The script runs the selected tests and checks trace output before exiting QEMU automatically.

Record the lab machine, date, compiler, QEMU version, CPU work ratio, trace lines for parent/child/parent and memory test output from that run. Attach the real console log. No build or boot success is claimed here for the revised kernel.
