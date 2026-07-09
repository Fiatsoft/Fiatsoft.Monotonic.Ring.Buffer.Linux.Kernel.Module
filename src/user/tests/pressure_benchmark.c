// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <sched.h>
#include <getopt.h>

volatile int stop = 0;

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s [COMMAND]\n", prog);
    printf("\n");
    printf("Description:\n");
    printf("  Runs a latency benchmark while generating CPU scheduler pressure.\n");
    printf("\n");
    printf("Arguments:\n");
    printf("  COMMAND  Shell command to execute.\n");
    printf("           Defaults to:\n");
    printf("\n");
    printf("           ./build/user/tools/latency_benchmark \\\n");
    printf("               --dev msft \\\n");
    printf("               --duration 3 \\\n");
    printf("               --samples 3333\n");
    printf("\n");
    printf("Examples:\n");
    printf("  %s ./build/user/tools/latency_benchmark --dev msft  --duration 3 --samples 3333\n", prog);
    printf("  %s \n", prog);
} 

void *cpu_hog(void *arg)
{
    (void)arg;
    while (!stop) {
        asm volatile("" ::: "memory");
    }
    return NULL;
  }
  
  int main(int argc, char *argv[])
  {
    const char *latency_test_command_default = "./build/user/tools/latency_benchmark --dev msft  --duration 3 --samples 3333";
    const char *latency_test_command;
    static struct option opts[] = {
        {"help",  no_argument, 0, 'h'},
        {0,0,0,0}
    };

    int c;
    while ((c = getopt_long(argc, argv, "h", opts, NULL)) != -1) {
        switch (c) {
          case 'h': usage(argv[0]); return 0;
        }
    }
    if (optind == argc)
        latency_test_command = latency_test_command_default;
    else
        latency_test_command = argv[optind];

  pthread_t hogs[4];

  // create scheduler pressure
  for (int i = 0; i < 4; i++)
      pthread_create(&hogs[i], NULL, cpu_hog, NULL);

  // run your ring test here
  system(latency_test_command);

  stop = 1;

  for (int i = 0; i < 4; i++)
      pthread_join(hogs[i], NULL);

  return 0;
}