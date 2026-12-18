#include "task.h"

#include <SDL.h>

typedef struct {
    TASK_FUNC func;
    void *context;
} JOB;

static SDL_Thread *m_Thread = NULL;
static JOB m_Job;
static SDL_atomic_t m_Finished;
static SDL_atomic_t m_Cancelled;
static SDL_atomic_t m_Done;
static SDL_atomic_t m_Total;
static int m_Result = 0;

static int run(void *const data)
{
    JOB *const job = data;
    m_Result = job->func(job->context);
    SDL_AtomicSet(&m_Finished, 1);
    return 0;
}

bool Task_Start(const char *const name, const TASK_FUNC func, void *const context)
{
    if (m_Thread != NULL) {
        return false;
    }
    m_Job = (JOB) { func, context };
    SDL_AtomicSet(&m_Finished, 0);
    SDL_AtomicSet(&m_Cancelled, 0);
    SDL_AtomicSet(&m_Done, 0);
    SDL_AtomicSet(&m_Total, 0);
    m_Thread = SDL_CreateThread(run, name, &m_Job);
    return m_Thread != NULL;
}

bool Task_IsRunning(void)
{
    return m_Thread != NULL;
}

bool Task_Collect(int *const result)
{
    if (m_Thread == NULL || !SDL_AtomicGet(&m_Finished)) {
        return false;
    }
    SDL_WaitThread(m_Thread, NULL);
    m_Thread = NULL;
    if (result != NULL) {
        *result = m_Result;
    }
    return true;
}

void Task_Cancel(void)
{
    SDL_AtomicSet(&m_Cancelled, 1);
}

bool Task_IsCancelled(void)
{
    return SDL_AtomicGet(&m_Cancelled) != 0;
}

void Task_Wait(void)
{
    if (m_Thread != NULL) {
        SDL_WaitThread(m_Thread, NULL);
        m_Thread = NULL;
    }
}

void Task_SetProgress(const int64_t done, const int64_t total)
{
    SDL_AtomicSet(&m_Done, (int)done);
    SDL_AtomicSet(&m_Total, (int)total);
}

void Task_GetProgress(int64_t *const done, int64_t *const total)
{
    *done = SDL_AtomicGet(&m_Done);
    *total = SDL_AtomicGet(&m_Total);
}
