#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0; // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;

  argint(0, &n);
  argint(1, &t);
  addr = myproc()->sz;

  if (t == SBRK_EAGER || n < 0) {
    if (growproc(n) < 0) {
      return -1;
    }
  } else {
    // Lazily allocate memory for this process: increase its memory
    // size but don't allocate memory. If the processes uses the
    // memory, vmfault() will allocate it.
    if (addr + n < addr)
      return -1;
    if (addr + n > TRAPFRAME)
      return -1;
    // Reserve address space only within the inherited page cap.
    int limit = myproc()->memlimit;
    if (limit > 0 && addr + n > (uint64)limit * PGSIZE)
      return -1;
    myproc()->sz += n;
  }
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if (n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while (ticks - ticks0 < n) {
    if (killed(myproc())) {
      release(&tickslock);
      return -1;
    }
    sleep_prepare(&ticks);
    release(&tickslock);
    sleep();
    acquire(&tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}


// Set the calling process's CPU scheduling weight.
uint64
sys_setprocweight(void)
{
  int weight;
  struct proc *p = myproc();

  argint(0, &weight);
  if (weight < 1 || weight > 100)
    return -1;

  acquire(&p->lock);
  p->weight = weight;
  release(&p->lock);

  return 0;
}


// Set the maximum allowed process memory in pages.
uint64
sys_setmemlimit(void)
{
  int pages;
  struct proc *p = myproc();

  argint(0, &pages);

  if (pages < 1 || pages > 1000000)
    return -1;

  acquire(&p->lock);
  if (PGROUNDUP(p->sz) / PGSIZE > (uint)pages) {
    release(&p->lock);
    return -1;
  }

  p->memlimit = pages;
  release(&p->lock);
  return 0;
}


// Enable or disable syscall tracing for the calling process.
uint64
sys_settrace(void)
{
  int enabled;
  struct proc *p = myproc();

  argint(0, &enabled);
  if (enabled != 0 && enabled != 1)
    return -1;

  acquire(&p->lock);
  p->trace_enabled = enabled;
  release(&p->lock);

  return 0;
}
