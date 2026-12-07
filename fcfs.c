#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef _WIN32
#include <windows.h>
#define WAIT_ONE_TICK() Sleep(1000)
#else
#include <unistd.h>
#define WAIT_ONE_TICK() sleep(1)
#endif

#ifndef TICK_DELAY
#define TICK_DELAY 1
#endif

#define MAX_NAME_LENGTH 50
#define MAX_LINE_LENGTH 256
#define MAX_KILL_EVENTS 100
#define HASH_TABLE_SIZE 31
#define NO_PROCESS -1

typedef enum { READY, RUNNING, WAITING, TERMINATED } ProcessState;

typedef struct {
    char processName[MAX_NAME_LENGTH];
    int pid;
    int cpuBurstTime;
    int ioStartTime;
    int ioDurationTime;
    int cpuTimeExecuted;
    int ioTimeRemaining;
    int completionTime;
    int wasKilled;
    ProcessState state;
} PCB;

typedef struct HashEntry {
    int pid;
    PCB *pcb;
    struct HashEntry *next;
} HashEntry;

typedef struct QueueNode {
    int pid;
    struct QueueNode *next;
} QueueNode;

typedef struct {
    QueueNode *front;
    QueueNode *rear;
} Queue;

typedef struct {
    int targetPid;
    int killTime;
} KillEvent;

typedef struct {
    HashEntry *pcbTable[HASH_TABLE_SIZE];
    Queue readyQueue;
    Queue waitingQueue;
    Queue terminatedQueue;
    KillEvent killEvents[MAX_KILL_EVENTS];
    int killEventCount;
    int runningPid;
    int currentTime;
    int totalProcesses;
    int finishedProcesses;
    int *timelinePids;
    int timelineLength;
    int timelineCapacity;
} Scheduler;

int enqueue(Queue *queue, int pid){
    QueueNode *newNode = malloc(sizeof(QueueNode));
    if(newNode == NULL){
        return 0;
    }
    newNode->pid = pid;
    newNode->next = NULL;
    if(queue->rear == NULL){
        queue->front = newNode;
    } else {
        queue->rear->next = newNode;
    }
    queue->rear = newNode;
    return 1;
}

void enqueueOrExit(Queue *queue, int pid){
    if(!enqueue(queue, pid)){
        printf("Out of memory\n");
        exit(1);
    }
}

int dequeue(Queue *queue, int *pidOut){
    if(queue->front == NULL){
        return 0;
    }
    QueueNode *removedNode = queue->front;
    *pidOut = removedNode->pid;
    queue->front = removedNode->next;
    if(queue->front == NULL){
        queue->rear = NULL;
    }
    free(removedNode);
    return 1;
}

int removePidFromQueue(Queue *queue, int pid){
    QueueNode *current = queue->front, *previous = NULL;
    while(current != NULL && current->pid != pid){
        previous = current;
        current = current->next;
    }
    if(current == NULL){
        return 0;
    }
    if(previous == NULL){
        queue->front = current->next;
    } else {
        previous->next = current->next;
    }
    if(current == queue->rear){
        queue->rear = previous;
    }
    free(current);
    return 1;
}

void freeQueue(Queue *queue){
    while(queue->front != NULL){
        int discardedPid;
        dequeue(queue, &discardedPid);
    }
}

int hashFunction(int pid){
    return pid % HASH_TABLE_SIZE;
}

int hashMapInsert(HashEntry *buckets[], PCB *pcb){
    int bucketIndex = hashFunction(pcb->pid);
    HashEntry *newEntry = malloc(sizeof(HashEntry));
    if(newEntry == NULL){
        return 0;
    }
    newEntry->pid = pcb->pid;
    newEntry->pcb = pcb;
    newEntry->next = buckets[bucketIndex];
    buckets[bucketIndex] = newEntry;
    return 1;
}

PCB *hashMapFind(HashEntry *buckets[], int pid){
    if(pid <= 0){
        return NULL;
    }
    HashEntry *currentEntry = buckets[hashFunction(pid)];
    while(currentEntry != NULL){
        if(currentEntry->pid == pid){
            return currentEntry->pcb;
        }
        currentEntry = currentEntry->next;
    }
    return NULL;
}

void hashMapFree(HashEntry *buckets[]){
    for(int bucketIndex = 0; bucketIndex < HASH_TABLE_SIZE; bucketIndex++){
        HashEntry *currentEntry = buckets[bucketIndex];
        while(currentEntry != NULL){
            HashEntry *nextEntry = currentEntry->next;
            free(currentEntry->pcb);
            free(currentEntry);
            currentEntry = nextEntry;
        }
        buckets[bucketIndex] = NULL;
    }
}

void initScheduler(Scheduler *scheduler){
    memset(scheduler, 0, sizeof(Scheduler));
    scheduler->runningPid = NO_PROCESS;
}

void freeScheduler(Scheduler *scheduler){
    hashMapFree(scheduler->pcbTable);
    freeQueue(&scheduler->readyQueue);
    freeQueue(&scheduler->waitingQueue);
    freeQueue(&scheduler->terminatedQueue);
    free(scheduler->timelinePids);
    scheduler->timelinePids = NULL;
}

int addProcess(Scheduler *scheduler, const char *processName, int pid, int cpuBurstTime,
               int ioStartTime, int ioDurationTime){
    if(pid <= 0 || cpuBurstTime <= 0 || ioStartTime < 0 || ioDurationTime < 0){
        printf("Invalid values for process %s, ignored\n", processName);
        return 0;
    }
    if(hashMapFind(scheduler->pcbTable, pid) != NULL){
        printf("Duplicate PID %d, ignored\n", pid);
        return 0;
    }
    if(ioDurationTime > 0 && (ioStartTime < 1 || ioStartTime >= cpuBurstTime)){
        printf("Process %s: I/O start must be at least 1 and before the burst ends, I/O ignored\n",
               processName);
        ioDurationTime = 0;
    }
    PCB *newPcb = calloc(1, sizeof(PCB));
    if(newPcb == NULL){
        printf("Out of memory\n");
        return 0;
    }
    strncpy(newPcb->processName, processName, MAX_NAME_LENGTH - 1);
    newPcb->pid = pid;
    newPcb->cpuBurstTime = cpuBurstTime;
    newPcb->ioStartTime = ioStartTime;
    newPcb->ioDurationTime = ioDurationTime;
    newPcb->state = READY;
    if(!hashMapInsert(scheduler->pcbTable, newPcb)){
        free(newPcb);
        printf("Out of memory\n");
        return 0;
    }
    enqueueOrExit(&scheduler->readyQueue, pid);
    scheduler->totalProcesses++;
    return 1;
}

int addKillEvent(Scheduler *scheduler, int targetPid, int killTime){
    if(targetPid <= 0 || killTime < 0){
        printf("Invalid KILL event ignored\n");
        return 0;
    }
    if(scheduler->killEventCount == MAX_KILL_EVENTS){
        printf("Too many KILL events, ignored\n");
        return 0;
    }
    scheduler->killEvents[scheduler->killEventCount].targetPid = targetPid;
    scheduler->killEvents[scheduler->killEventCount].killTime = killTime;
    scheduler->killEventCount++;
    return 1;
}

int equalsIgnoreCase(const char *firstText, const char *secondText){
    while(*firstText != '\0' && *secondText != '\0'){
        if(tolower((unsigned char)*firstText) != tolower((unsigned char)*secondText)){
            return 0;
        }
        firstText++;
        secondText++;
    }
    return *firstText == *secondText;
}

void readInput(Scheduler *scheduler){
    char inputLine[MAX_LINE_LENGTH];
   
    while(fgets(inputLine, sizeof(inputLine), stdin) != NULL){
        char firstToken[MAX_NAME_LENGTH];
        int pid, cpuBurstTime, ioStartTime, ioDurationTime;
        int killPid, killTime;
        if(sscanf(inputLine, "%49s", firstToken) != 1){
            continue;
        }
        if(equalsIgnoreCase(firstToken, "END")){
            break;
        }
        if(sscanf(inputLine, "%49s %d %d %d %d", firstToken, &pid, &cpuBurstTime, &ioStartTime,
                  &ioDurationTime) == 5){
            addProcess(scheduler, firstToken, pid, cpuBurstTime, ioStartTime, ioDurationTime);
        } else if(sscanf(inputLine, "%49s %d %d", firstToken, &killPid, &killTime) == 3
                  && equalsIgnoreCase(firstToken, "KILL")){
            addKillEvent(scheduler, killPid, killTime);
        } else {
            printf("Invalid line ignored: %s", inputLine);
        }
    }
}

void terminateProcess(Scheduler *scheduler, PCB *process, int completionTime, int wasKilled){
    process->state = TERMINATED;
    process->completionTime = completionTime;
    process->wasKilled = wasKilled;
    enqueueOrExit(&scheduler->terminatedQueue, process->pid);
    scheduler->finishedProcesses++;
}

void applyKillEvents(Scheduler *scheduler){
    for(int eventIndex = 0; eventIndex < scheduler->killEventCount; eventIndex++){
        KillEvent *killEvent = &scheduler->killEvents[eventIndex];
        if(killEvent->killTime != scheduler->currentTime){
            continue;
        }
        PCB *process = hashMapFind(scheduler->pcbTable, killEvent->targetPid);
        if(process == NULL || process->state == TERMINATED){
            printf("[t=%d] KILL %d ignored: no active process with that PID\n",
                   scheduler->currentTime, killEvent->targetPid);
            continue;
        }
        if(process->state == RUNNING){
            scheduler->runningPid = NO_PROCESS;
        } else if(process->state == READY){
            removePidFromQueue(&scheduler->readyQueue, process->pid);
        } else {
            removePidFromQueue(&scheduler->waitingQueue, process->pid);
        }
        printf("[t=%d] KILL %s (PID %d) terminated\n", scheduler->currentTime,
               process->processName, process->pid);
        terminateProcess(scheduler, process, scheduler->currentTime, 1);
    }
}

void dispatchNextProcess(Scheduler *scheduler){
    int nextPid;
    if(scheduler->runningPid != NO_PROCESS){
        return;
    }
    if(dequeue(&scheduler->readyQueue, &nextPid)){
        PCB *process = hashMapFind(scheduler->pcbTable, nextPid);
        process->state = RUNNING;
        scheduler->runningPid = nextPid;
        printf("[t=%d] Dispatch %s (PID %d)\n", scheduler->currentTime, process->processName,
               process->pid);
    }
}

void updateWaitingQueue(Scheduler *scheduler){
    QueueNode *currentNode = scheduler->waitingQueue.front;
    while(currentNode != NULL){
        QueueNode *nextNode = currentNode->next;
        PCB *process = hashMapFind(scheduler->pcbTable, currentNode->pid);
        process->ioTimeRemaining--;
        if(process->ioTimeRemaining == 0){
            removePidFromQueue(&scheduler->waitingQueue, process->pid);
            process->state = READY;
            enqueueOrExit(&scheduler->readyQueue, process->pid);
            printf("[t=%d] %s (PID %d) I/O complete, back to Ready queue\n",
                   scheduler->currentTime + 1, process->processName, process->pid);
        }
        currentNode = nextNode;
    }
}

void recordTimeline(Scheduler *scheduler, int pid){
    if(scheduler->timelineLength == scheduler->timelineCapacity){
        int newCapacity = (scheduler->timelineCapacity == 0) ? 64 : scheduler->timelineCapacity * 2;
        int *resizedTimeline = realloc(scheduler->timelinePids, (size_t)newCapacity * sizeof(int));
        if(resizedTimeline == NULL){
            printf("Out of memory\n");
            exit(1);
        }
        scheduler->timelinePids = resizedTimeline;
        scheduler->timelineCapacity = newCapacity;
    }
    scheduler->timelinePids[scheduler->timelineLength++] = pid;
}

void runOneTick(Scheduler *scheduler){
    applyKillEvents(scheduler);
    dispatchNextProcess(scheduler);
    PCB *runningProcess = (scheduler->runningPid == NO_PROCESS)
                              ? NULL
                              : hashMapFind(scheduler->pcbTable, scheduler->runningPid);
    recordTimeline(scheduler, scheduler->runningPid);
    if(runningProcess != NULL){
        runningProcess->cpuTimeExecuted++;
        printf("[t=%d] %s (PID %d) runs, CPU %d/%d\n", scheduler->currentTime,
               runningProcess->processName, runningProcess->pid, runningProcess->cpuTimeExecuted,
               runningProcess->cpuBurstTime);
    } else {
        printf("[t=%d] CPU idle\n", scheduler->currentTime);
    }
    updateWaitingQueue(scheduler);
    if(runningProcess != NULL){
        if(runningProcess->cpuTimeExecuted == runningProcess->cpuBurstTime){
            printf("[t=%d] %s (PID %d) finished\n", scheduler->currentTime + 1,
                   runningProcess->processName, runningProcess->pid);
            terminateProcess(scheduler, runningProcess, scheduler->currentTime + 1, 0);
            scheduler->runningPid = NO_PROCESS;
        } else if(runningProcess->ioDurationTime > 0
                  && runningProcess->cpuTimeExecuted == runningProcess->ioStartTime){
            runningProcess->state = WAITING;
            runningProcess->ioTimeRemaining = runningProcess->ioDurationTime;
            enqueueOrExit(&scheduler->waitingQueue, runningProcess->pid);
            scheduler->runningPid = NO_PROCESS;
            printf("[t=%d] %s (PID %d) starts I/O for %d units, moved to Waiting queue\n",
                   scheduler->currentTime + 1, runningProcess->processName, runningProcess->pid,
                   runningProcess->ioDurationTime);
        }
    }
    scheduler->currentTime++;
}

void simulate(Scheduler *scheduler){
    printf("\nStarting simulation\n");
    while(scheduler->finishedProcesses < scheduler->totalProcesses){
        runOneTick(scheduler);
        if(TICK_DELAY){
            WAIT_ONE_TICK();
        }
    }
    printf("[t=%d] All processes terminated\n", scheduler->currentTime);
}

void printTimeline(Scheduler *scheduler){
    if(scheduler->timelineLength == 0){
        return;
    }
    printf("\nExecution timeline:\n");
    int segmentStart = 0;
    for(int tickIndex = 1; tickIndex <= scheduler->timelineLength; tickIndex++){
        if(tickIndex == scheduler->timelineLength
           || scheduler->timelinePids[tickIndex] != scheduler->timelinePids[segmentStart]){
            if(scheduler->timelinePids[segmentStart] == NO_PROCESS){
                printf("| %d-%d IDLE ", segmentStart, tickIndex);
            } else {
                PCB *process = hashMapFind(scheduler->pcbTable, scheduler->timelinePids[segmentStart]);
                printf("| %d-%d %s ", segmentStart, tickIndex, process->processName);
            }
            segmentStart = tickIndex;
        }
    }
    printf("|\n");
}

void printReport(Scheduler *scheduler){
    printf("\n%-6s %-14s %-10s %-6s %-11s %-8s %s\n", "PID", "Name", "CPU Burst", "I/O",
           "Turnaround", "Waiting", "Status");
    int terminatedPid;
    while(dequeue(&scheduler->terminatedQueue, &terminatedPid)){
        PCB *process = hashMapFind(scheduler->pcbTable, terminatedPid);
        int turnaroundTime = process->completionTime;
        int waitingTime = turnaroundTime - process->cpuTimeExecuted;
        char statusText[32];
        if(process->wasKilled){
            snprintf(statusText, sizeof(statusText), "KILLED at %d", process->completionTime);
        } else {
            snprintf(statusText, sizeof(statusText), "OK");
        }
        printf("%-6d %-14s %-10d %-6d %-11d %-8d %s\n", process->pid, process->processName,
               process->cpuBurstTime, process->ioDurationTime, turnaroundTime, waitingTime,
               statusText);
    }
}

int main(){
    Scheduler scheduler;
    initScheduler(&scheduler);
    readInput(&scheduler);
    if(scheduler.totalProcesses == 0){
        printf("No processes to schedule\n");
        freeScheduler(&scheduler);
        return 0;
    }
    simulate(&scheduler);
    printTimeline(&scheduler);
    printReport(&scheduler);
    freeScheduler(&scheduler);
    return 0;
}
