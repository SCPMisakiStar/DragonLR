#include "common.h"
#include "sys/heap.h"
#include "sys/queue.h"

extern void *memset(void *dst, s32 value, u32 size);

/* Takes a node from the free list, else the next unused one of the pool; NULL when full or unavailable. */
QueueNode *Queue_AllocNode(Queue *queue) {
    QueueNode *node;

    if (queue == NULL || queue->nodes == NULL || queue->capacity <= 0) {
        return NULL;
    }
    if (queue->freeList != NULL) {
        node = queue->freeList;
        queue->freeList = node->next;
    } else if (queue->used < queue->capacity) {
        node = &queue->nodes[queue->used++];
    } else {
        return NULL;
    }
    return node;
}

/* Last queued node, or NULL when empty. */
QueueNode *Queue_GetTail(Queue *queue) {
    QueueNode *tail = NULL;
    QueueNode *node;

    if (queue == NULL) {
        return NULL;
    }
    node = queue->head;
    while (node != NULL) {
        tail = node;
        node = node->next;
    }
    return tail;
}

/* Clears the queue and allocates its node pool. A failed or invalid allocation leaves it empty and unavailable. */
void Queue_Init(Queue *queue, s32 capacity) {
    if (queue == NULL) {
        return;
    }
    memset(queue, 0, sizeof(Queue));
    if (capacity <= 0 || (u32)capacity > 0x7FFFFFFFU / sizeof(QueueNode)) {
        return;
    }
    queue->nodes = Heap_Alloc((s32)((u32)capacity * sizeof(QueueNode)), 0x20, 0, HEAP_ANY);
    if (queue->nodes == NULL) {
        return;
    }
    queue->capacity = capacity;
    memset(queue->nodes, 0, (u32)capacity * sizeof(QueueNode));
}

/* Frees the node pool and leaves the queue in an empty, unavailable state. */
void Queue_Destroy(Queue *queue) {
    if (queue != NULL) {
        if (queue->nodes != NULL) {
            Heap_Free(queue->nodes);
        }
        queue->capacity = 0;
        queue->nodes = NULL;
        queue->freeList = NULL;
        queue->head = NULL;
        queue->used = 0;
    }
}

/* Drops every queued value. */
void Queue_Clear(Queue *queue) {
    if (queue != NULL) {
        queue->freeList = NULL;
        queue->head = NULL;
        queue->used = 0;
    }
}

/* Appends a value; returns it, or NULL when the queue is full or unavailable. */
void *Queue_Push(Queue *queue, void *value) {
    QueueNode *node;
    QueueNode *tail;

    /* NULL is the empty/failure sentinel used by Queue_Peek and Queue_Pop. */
    if (value == NULL) {
        return NULL;
    }
    node = Queue_AllocNode(queue);
    if (node == NULL) {
        return NULL;
    }
    node->value = value;
    tail = Queue_GetTail(queue);
    if (tail == NULL) {
        queue->head = node;
    } else {
        tail->next = node;
    }
    node->next = NULL;
    return node->value;
}

/* Oldest value without removing it, or NULL when empty. */
void *Queue_Peek(Queue *queue) {
    QueueNode *node;
    if (queue == NULL) {
        return NULL;
    }
    node = queue->head;
    return node != NULL ? node->value : NULL;
}

/* Removes and returns the oldest value, or NULL when empty. The node goes back on the free list. */
void *Queue_Pop(Queue *queue) {
    QueueNode *node;
    void *value;

    if (queue == NULL || queue->head == NULL) {
        return NULL;
    }
    node = queue->head;
    queue->head = node->next;
    node->next = queue->freeList;
    queue->freeList = node;
    value = node->value;
    return value;
}

/* Number of queued values. */
s32 Queue_Count(Queue *queue) {
    s32 count = 0;
    QueueNode *node;
    QueueNode *next;

    if (queue == NULL) {
        return 0;
    }
    node = queue->head;
    if (node != NULL) {
        do {
            next = node->next;
            count++;
            node = next;
        } while (next != NULL);
    }
    return count;
}
