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

  // Both workers use the same tick window. Use CPUS=1 for CPU-share comparison.
  int results[2], start = uptime() + 20, finish = start + 120;
  if (pipe(results) < 0) exit(1);
  int weights[2] = {10, 40};
  struct sample { int weight; uint64 work; } sample;
  for (int i = 0; i < 2; ++i) {
    int pid = fork();
    if (pid < 0) exit(1);
    if (pid == 0) {
      close(results[0]);
      if (setprocweight(weights[i]) != 0) exit(1);
      while (uptime() < start) pause(1);
      volatile uint64 counter = 0;
      while (uptime() < finish) {
        for (int j = 0; j < 10000; ++j) counter++;
      }
      sample.weight = weights[i];
      sample.work = counter;
      if (write(results[1], &sample, sizeof(sample)) != sizeof(sample)) exit(1);
      close(results[1]);
      exit(0);
    }
  }
  close(results[1]);
  uint64 low = 0, high = 0;
  for (int i = 0; i < 2; ++i) {
    if (read(results[0], &sample, sizeof(sample)) != sizeof(sample)) exit(1);
    printf("weight %d: work %lu\n", sample.weight, sample.work);
    if (sample.weight == 10) low = sample.work;
    if (sample.weight == 40) high = sample.work;
  }
  close(results[0]);
  for (int i = 0; i < 2; ++i) {
    int status = -1;
    if (wait(&status) < 0 || status != 0) exit(1);
  }
  if (!low || !high) exit(1);
  printf("high/low CPU work ratio x100 = %lu\n", high * 100 / low);
  if (high <= low) {
    printf("FAIL: higher weight did not receive more work (use CPUS=1)\n");
    exit(1);
  }
  printf("ALL WEIGHTTEST CHECKS PASSED\n");
  exit(0);
}
