#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>

typedef struct {
    int *data;
    int capacity;
    int front;
    int rear;
    int count;
    pthread_mutex_t lock;
    pthread_cond_t notFull;
    pthread_cond_t notEmpty;
} Buffer;

typedef struct {
    int *values;
    int start;
    int end;
} ProducerArgs;

typedef struct {
    int quota;
} ConsumerArgs;

Buffer buffer;
long long totalCount = 0;
long long totalSum = 0;
pthread_mutex_t statsLock = PTHREAD_MUTEX_INITIALIZER;

int initializeBuffer(int capacity) {
    buffer.data = malloc(capacity * sizeof(int));
    if (!buffer.data)
        return 0;
    buffer.capacity = capacity;
    buffer.front = 0;
    buffer.rear = 0;
    buffer.count = 0;
    pthread_mutex_init(&buffer.lock, NULL);
    pthread_cond_init(&buffer.notFull, NULL);
    pthread_cond_init(&buffer.notEmpty, NULL);
    return 1;
}

void insert(int value) {
    pthread_mutex_lock(&buffer.lock);
    while (buffer.count == buffer.capacity)
        pthread_cond_wait(&buffer.notFull, &buffer.lock);
    buffer.data[buffer.rear] = value;
    buffer.rear = (buffer.rear + 1) % buffer.capacity;
    buffer.count++;
    pthread_cond_signal(&buffer.notEmpty);
    pthread_mutex_unlock(&buffer.lock);
}

int removeItem(void) {
    pthread_mutex_lock(&buffer.lock);
    while (buffer.count == 0)
        pthread_cond_wait(&buffer.notEmpty, &buffer.lock);
    int value = buffer.data[buffer.front];
    buffer.front = (buffer.front + 1) % buffer.capacity;
    buffer.count--;
    pthread_cond_signal(&buffer.notFull);
    pthread_mutex_unlock(&buffer.lock);
    return value;
}

void *produce(void *arg) {
    ProducerArgs *p = arg;
    for (int i = p->start; i < p->end; i++)
        insert(p->values[i]);
    return NULL;
}

void *consume(void *arg) {
    ConsumerArgs *c = arg;
    long long count = 0, sum = 0;
    for (int i = 0; i < c->quota; i++) {
        sum += removeItem();
        count++;
    }
    pthread_mutex_lock(&statsLock);
    totalCount += count;
    totalSum += sum;
    pthread_mutex_unlock(&statsLock);
    return NULL;
}

void destroyBuffer(void) {
    pthread_mutex_destroy(&buffer.lock);
    pthread_cond_destroy(&buffer.notFull);
    pthread_cond_destroy(&buffer.notEmpty);
    free(buffer.data);
    buffer.data = NULL;
}

void split(int n, int parts, int index, int *start, int *count) {
    int base = n / parts, rem = n % parts;
    *count = base + (index < rem ? 1 : 0);
    *start = index * base + (index < rem ? index : rem);
}

int main() {
    int n, p, c, s;
    if (scanf("%d %d %d %d", &n, &p, &c, &s) != 4 || n < 1 || p < 1 || c < 1 || s < 1) {
        fprintf(stderr, "invalid input\n");
        return 1;
    }

    int *values = malloc(n * sizeof(int));
    if (!values)
        return 1;
    for (int i = 0; i < n; i++) {
        if (scanf("%d", &values[i]) != 1 || values[i] <= 0) {
            fprintf(stderr, "invalid element\n");
            free(values);
            return 1;
        }
    }

    if (!initializeBuffer(s)) {
        free(values);
        return 1;
    }

    pthread_t *producers = malloc(p * sizeof(pthread_t));
    pthread_t *consumers = malloc(c * sizeof(pthread_t));
    ProducerArgs *pargs = malloc(p * sizeof(ProducerArgs));
    ConsumerArgs *cargs = malloc(c * sizeof(ConsumerArgs));

    for (int i = 0; i < p; i++) {
        int start, count;
        split(n, p, i, &start, &count);
        pargs[i] = (ProducerArgs){values, start, start + count};
        pthread_create(&producers[i], NULL, produce, &pargs[i]);
    }
    for (int i = 0; i < c; i++) {
        int start, count;
        split(n, c, i, &start, &count);
        cargs[i].quota = count;
        pthread_create(&consumers[i], NULL, consume, &cargs[i]);
    }

    for (int i = 0; i < p; i++)
        pthread_join(producers[i], NULL);
    for (int i = 0; i < c; i++)
        pthread_join(consumers[i], NULL);

    printf("Total elements consumed: %lld\n", totalCount);
    printf("Sum of elements: %lld\n", totalSum);

    destroyBuffer();
    free(producers);
    free(consumers);
    free(pargs);
    free(cargs);
    free(values);
    return 0;
}