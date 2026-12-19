#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PAGE_SIZE 4096

int
main(void)
{
  uint64 current_size = (uint64)sbrk(0);
  int current_pages = (current_size + PAGE_SIZE - 1) / PAGE_SIZE;
  int limit = current_pages + 1;

  printf("setmemlimit syscall test\n");

  if (setmemlimit(0) != -1 || setmemlimit(-1) != -1) {
    printf("FAIL: invalid limit validation\n");
    exit(1);
  }
  printf("PASS: invalid limit validation\n");

  if (setmemlimit(limit) != 0) {
    printf("FAIL: could not set memory limit\n");
    exit(1);
  }
  printf("PASS: memory limit set\n");

  if (sbrk(PAGE_SIZE) == (char*)-1) {
    printf("FAIL: allocation within limit\n");
    exit(1);
  }
  printf("PASS: allocation within limit\n");

  if (sbrk(PAGE_SIZE) != (char*)-1) {
    printf("FAIL: memory limit was not enforced\n");
    exit(1);
  }
  printf("PASS: memory limit enforced\n");

  int pid = fork();
  if (pid < 0) {
    printf("FAIL: fork\n");
    exit(1);
  }

  if (pid == 0) {
    if (sbrk(PAGE_SIZE) == (char*)-1) {
      printf("PASS: child inherited memory limit\n");
      exit(0);
    }
    printf("FAIL: child did not inherit memory limit\n");
    exit(1);
  }

  int status = -1;
  wait(&status);
  if (status != 0) {
    printf("FAIL: child test\n");
    exit(1);
  }

  printf("ALL MEMTEST CHECKS PASSED\n");
  exit(0);
}
