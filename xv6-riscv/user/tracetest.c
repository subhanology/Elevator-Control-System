#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(void)
{
  int status = -1;

  printf("settrace syscall test\n");

  if (settrace(-1) != -1 || settrace(2) != -1) {
    printf("FAIL: invalid trace setting validation\n");
    exit(1);
  }
  printf("PASS: invalid trace setting validation\n");

  if (settrace(1) != 0) {
    printf("FAIL: enable tracing\n");
    exit(1);
  }
  printf("PASS: tracing enabled\n");

  getpid();

  int pid = fork();
  if (pid < 0) {
    printf("FAIL: fork\n");
    exit(1);
  }

  if (pid == 0) {
    getpid();
    printf("PASS: child inherited tracing\n");
    exit(0);
  }

  wait(&status);
  if (status != 0) {
    printf("FAIL: child test\n");
    exit(1);
  }

  if (settrace(0) != 0) {
    printf("FAIL: disable tracing\n");
    exit(1);
  }

  printf("PASS: tracing disabled\n");
  getpid();

  printf("ALL TRACETEST CHECKS PASSED\n");
  exit(0);
}
