#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

static void
fail(void)
{
  settrace(0);
  printf("FAIL: trace controls or inheritance test\\n");
  exit(1);
}

int
main(void)
{
  int parent = getpid(), status = -1;
  if (settrace(-1) != -1 || settrace(2) != -1 || settrace(1) != 0)
    fail();
  if (getpid() != parent)
    fail();
  int child = fork();
  if (child < 0)
    fail();
  if (child == 0) {
    int self = getpid(); // Inherited trace must emit this call.
    if (self == parent || settrace(0) != 0 || getpid() != self)
      fail();
    exit(0);
  }
  if (wait(&status) != child || status != 0 || getpid() != parent)
    fail();
  if (settrace(0) != 0 || getpid() != parent)
    fail();
  printf("TRACE_EXPECT parent=%d child=%d\\n", parent, child);
  printf("ALL TRACETEST CHECKS PASSED\\n");
  exit(0);
}
