#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <semaphore.h>

#define W_MAX 4

typedef struct Car {
    int id;
    char dir;
    int weight;
    int delay_ms;
    int cross_ms;
    sem_t wake_sem;
    struct Car *next;
} Car;

static sem_t mutex;
static FILE *log_fp = NULL;
static struct timespec t_start;

static char cur_dir = 0;
static int on_bridge = 0;
static int cur_weight = 0;

static Car *wait_N_head = NULL, *wait_N_tail = NULL;
static Car *wait_S_head = NULL, *wait_S_tail = NULL;

static long long now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (ts.tv_sec - t_start.tv_sec) * 1000000LL +
           (ts.tv_nsec - t_start.tv_nsec) / 1000LL;
}

static void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec req = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&req, NULL);
}

static void log_event(const Car *c, const char *ev, int weight_after) {
    fprintf(log_fp, "%lld %d %c %d NORM %s %d\n",
            now_us(), c->id, c->dir, c->weight, ev, weight_after);
    fflush(log_fp);
}

static void enqueue(Car **head, Car **tail, Car *c) {
    c->next = NULL;
    if (*tail == NULL) *head = *tail = c;
    else { (*tail)->next = c; *tail = c; }
}

static void remove_car(Car **head, Car **tail, Car *prev, Car *curr) {
    if (prev == NULL) *head = curr->next;
    else prev->next = curr->next;
    if (*tail == curr) *tail = prev;
    curr->next = NULL;
}

static void schedule_v1(void) {
    if (on_bridge == 0) {
        cur_dir = 0;
        if (wait_N_head != NULL) cur_dir = 'N';
        else if (wait_S_head != NULL) cur_dir = 'S';
        else return;
    }

    Car **same_head = (cur_dir == 'N') ? &wait_N_head : &wait_S_head;
    Car **same_tail = (cur_dir == 'N') ? &wait_N_tail : &wait_S_tail;

    while (*same_head != NULL && cur_weight < W_MAX) {
        Car *prev = NULL, *curr = *same_head, *chosen = NULL, *chosen_prev = NULL;
        while (curr != NULL) {
            if (cur_weight + curr->weight <= W_MAX) {
                chosen = curr;
                chosen_prev = prev;
                break;
            }
            prev = curr;
            curr = curr->next;
        }
        if (chosen == NULL) break;

        remove_car(same_head, same_tail, chosen_prev, chosen);
        on_bridge++;
        cur_weight += chosen->weight;
        log_event(chosen, "ENTER", cur_weight);
        sem_post(&chosen->wake_sem);
    }
}

static void *car_thread(void *arg) {
    Car *c = (Car *)arg;
    sleep_ms(c->delay_ms);

    sem_wait(&mutex);
    log_event(c, "REQ", cur_weight);
    if (c->dir == 'N') enqueue(&wait_N_head, &wait_N_tail, c);
    else enqueue(&wait_S_head, &wait_S_tail, c);
    schedule_v1();
    sem_post(&mutex);

    sem_wait(&c->wake_sem);

    sleep_ms(c->cross_ms);

    sem_wait(&mutex);
    on_bridge--;
    cur_weight -= c->weight;
    log_event(c, "EXIT", cur_weight);
    schedule_v1();
    sem_post(&mutex);

    return NULL;
}

int main(int argc, char **argv) {
    const char *mode = (argc > 1) ? argv[1] : "opus";
    const char *out_name = (argc > 2) ? argv[2] : "pod_v1.log";

    log_fp = fopen(out_name, "w");
    if (!log_fp) { perror("fopen"); return 1; }

    clock_gettime(CLOCK_MONOTONIC, &t_start);
    sem_init(&mutex, 0, 1);

    int n = 10;
    Car *cars = calloc((size_t)n, sizeof(Car));
    pthread_t *th = calloc((size_t)n, sizeof(pthread_t));

    if (strcmp(mode, "opus") == 0) {
        /* Scenariul 1: masina 2 (S) asteapta dupa un flux continuu de masini din N */
        cars[0] = (Car){ .id = 1, .dir = 'N', .weight = 2, .delay_ms = 0,  .cross_ms = 60 };
        cars[1] = (Car){ .id = 2, .dir = 'S', .weight = 2, .delay_ms = 10, .cross_ms = 40 };
        for (int i = 2; i < n; i++) {
            cars[i] = (Car){ .id = i + 1, .dir = 'N', .weight = 2, .delay_ms = (i - 1) * 25, .cross_ms = 60 };
        }
    } else {
        /* Scenariul 2: masina grea 2 (N, 3t) depasita repetat de masini usoare (N, 1t) */
        cars[0] = (Car){ .id = 1, .dir = 'N', .weight = 2, .delay_ms = 0,  .cross_ms = 300 };
        cars[1] = (Car){ .id = 2, .dir = 'N', .weight = 3, .delay_ms = 10, .cross_ms = 40 };
        for (int i = 2; i < n; i++) {
            cars[i] = (Car){ .id = i + 1, .dir = 'N', .weight = 1, .delay_ms = 15 + (i - 2) * 15, .cross_ms = 30 };
        }
    }

    for (int i = 0; i < n; i++) {
        sem_init(&cars[i].wake_sem, 0, 0);
        pthread_create(&th[i], NULL, car_thread, &cars[i]);
    }
    for (int i = 0; i < n; i++) {
        pthread_join(th[i], NULL);
        sem_destroy(&cars[i].wake_sem);
    }

    sem_destroy(&mutex);
    fclose(log_fp);
    free(cars);
    free(th);
    return 0;
}
