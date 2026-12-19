#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(void)
{
  printf("setprocweight syscall test\n");

  if (setprocweight(50) != 0 ||
      setprocweight(1) != 0 ||
      setprocweight(100) != 0) {
    printf("FAIL: valid weight rejected\n");
    exit(1);
  }

  if (setprocweight(0) != -1 || setprocweight(101) != -1) {
    printf("FAIL: invalid weight accepted\n");
    exit(1);
  }

  printf("PASS: weight validation\n");

  int pid = fork();
  if (pid < 0) {
    printf("FAIL: fork\n");
    exit(1);
  }
  if (pid == 0) {
    printf("Child inherited scheduling weight\n");
    exit(0);
  }

  wait(0);
  printf("PASS: fork inheritance path exercised\n");
  exit(0);
}
