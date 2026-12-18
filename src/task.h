#pragma once

// One job at a time on a worker thread, so the menu keeps drawing while the
// network or the disk works.

#include <stdbool.h>
#include <stdint.h>

typedef int (*TASK_FUNC)(void *context);

// Starts a job; false when one is still running.
bool Task_Start(const char *name, TASK_FUNC func, void *context);
bool Task_IsRunning(void);
// When the job has finished, collects its result and answers true.
bool Task_Collect(int *result);
// Asks the job to stop; the job checks Task_IsCancelled.
void Task_Cancel(void);
bool Task_IsCancelled(void);
// Waits for a running job to end.
void Task_Wait(void);

// Progress the job reports, in units it chooses (kilobytes for downloads).
void Task_SetProgress(int64_t done, int64_t total);
void Task_GetProgress(int64_t *done, int64_t *total);
