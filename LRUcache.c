#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUCKET_COUNT 2003
#define MAX_VALUE_LENGTH 64
#define MIN_CAPACITY 1
#define MAX_CAPACITY 1000

typedef struct CacheNode {
    int key;
    char value[MAX_VALUE_LENGTH];
    struct CacheNode *prev;
    struct CacheNode *next;
} CacheNode;

typedef struct MapEntry {
    int key;
    CacheNode *node;
    struct MapEntry *next;
} MapEntry;

typedef struct {
    int capacity;
    int size;
    CacheNode *head;
    CacheNode *tail;
    MapEntry *buckets[BUCKET_COUNT];
} LRUCache;

static int getBucketIndex(int key) {
    return (unsigned int)key % BUCKET_COUNT;
}

static CacheNode *mapFind(LRUCache *cache, int key) {
    for (MapEntry *entry = cache->buckets[getBucketIndex(key)]; entry; entry = entry->next) {
        if (entry->key == key) {
            return entry->node;
        }
    }
    return NULL;
}

static void mapInsert(LRUCache *cache, int key, CacheNode *node) {
    int bucketIndex = getBucketIndex(key);
    MapEntry *newEntry = malloc(sizeof(MapEntry));
    newEntry->key = key;
    newEntry->node = node;
    newEntry->next = cache->buckets[bucketIndex];
    cache->buckets[bucketIndex] = newEntry;
}

static void mapRemove(LRUCache *cache, int key) {
    MapEntry **link = &cache->buckets[getBucketIndex(key)];
    while (*link) {
        if ((*link)->key == key) {
            MapEntry *removedEntry = *link;
            *link = removedEntry->next;
            free(removedEntry);
            return;
        }
        link = &(*link)->next;
    }
}

static void detachNode(LRUCache *cache, CacheNode *node) {
    if (node->prev) {
        node->prev->next = node->next;
    } else {
        cache->head = node->next;
    }
    if (node->next) {
        node->next->prev = node->prev;
    } else {
        cache->tail = node->prev;
    }
    node->prev = NULL;
    node->next = NULL;
}

static void insertAtHead(LRUCache *cache, CacheNode *node) {
    node->prev = NULL;
    node->next = cache->head;
    if (cache->head) {
        cache->head->prev = node;
    }
    cache->head = node;
    if (!cache->tail) {
        cache->tail = node;
    }
}

LRUCache *createCache(int capacity) {
    if (capacity < MIN_CAPACITY || capacity > MAX_CAPACITY) {
        return NULL;
    }
    LRUCache *cache = calloc(1, sizeof(LRUCache));
    cache->capacity = capacity;
    return cache;
}

void freeCache(LRUCache *cache) {
    CacheNode *currentNode = cache->head;
    while (currentNode) {
        CacheNode *nextNode = currentNode->next;
        free(currentNode);
        currentNode = nextNode;
    }
    for (int i = 0; i < BUCKET_COUNT; i++) {
        MapEntry *currentEntry = cache->buckets[i];
        while (currentEntry) {
            MapEntry *nextEntry = currentEntry->next;
            free(currentEntry);
            currentEntry = nextEntry;
        }
    }
    free(cache);
}

const char *get(LRUCache *cache, int key) {
    CacheNode *node = mapFind(cache, key);
    if (!node) {
        return NULL;
    }
    detachNode(cache, node);
    insertAtHead(cache, node);
    return node->value;
}

void put(LRUCache *cache, int key, const char *value) {
    CacheNode *existingNode = mapFind(cache, key);
    if (existingNode) {
        strcpy(existingNode->value, value);
        detachNode(cache, existingNode);
        insertAtHead(cache, existingNode);
        return;
    }

    if (cache->size == cache->capacity) {
        CacheNode *leastRecentlyUsed = cache->tail;
        detachNode(cache, leastRecentlyUsed);
        mapRemove(cache, leastRecentlyUsed->key);
        free(leastRecentlyUsed);
        cache->size--;
    }

    CacheNode *newNode = malloc(sizeof(CacheNode));
    newNode->key = key;
    strcpy(newNode->value, value);
    newNode->prev = NULL;
    newNode->next = NULL;
    mapInsert(cache, key, newNode);
    insertAtHead(cache, newNode);
    cache->size++;
}

int main(void) {
    LRUCache *cache = NULL;
    char inputLine[200];
    char command[50];

    while (fgets(inputLine, sizeof(inputLine), stdin)) {
        if (sscanf(inputLine, "%49s", command) != 1) {
            continue;
        }

        if (strcmp(command, "createCache") == 0) {
            int capacity;
            if (sscanf(inputLine, "%*s %d", &capacity) != 1) {
                printf("Wrong command\n");
                continue;
            }
            LRUCache *newCache = createCache(capacity);
            if (newCache) {
                if (cache) {
                    freeCache(cache);
                }
                cache = newCache;
            } else {
                printf("Invalid capacity\n");
            }
        } else if (strcmp(command, "put") == 0 && cache) {
            int key;
            char value[MAX_VALUE_LENGTH];
            if (sscanf(inputLine, "%*s %d %63s", &key, value) != 2) {
                printf("Wrong command\n");
                continue;
            }
            put(cache, key, value);
        } else if (strcmp(command, "get") == 0 && cache) {
            int key;
            if (sscanf(inputLine, "%*s %d", &key) != 1) {
                printf("Wrong command\n");
                continue;
            }
            const char *foundValue = get(cache, key);
            printf("%s\n", foundValue ? foundValue : "NULL");
        } else if (strcmp(command, "exit") == 0) {
            break;
        } else {
            printf("Wrong command\n");
        }
    }

    if (cache) {
        freeCache(cache);
    }
    return 0;
}