#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include <pthread.h>
#include <semaphore.h>

#define W_MAX   4
#define K_LIMIT 3
#define P_LIMIT 1

/* In medie soseste o masina la fiecare ARRIVAL_MS_PER_CAR ms. Daca masinile sosesc
 * mult mai repede decat pot trece podul, ambele cozi ajung mai lungi decat K si
 * regula f) nu mai poate fi respectata de niciun algoritm (ultima masina dintr-o
 * coada vede intrand toate masinile din coada opusa). */
#define ARRIVAL_MS_PER_CAR 50

typedef struct Car {
    int id;
    char dir;
    int weight;
    int delay_ms;
    int cross_ms;
    long long arr_seq;
    int opp_entered;
    int same_overtaken;
    sem_t wake_sem;
    struct Car *next;
} Car;

static sem_t mutex;
static FILE *log_fp = NULL;
static struct timespec t_start;

static char cur_dir = 0;
static int on_bridge = 0;
static int cur_weight = 0;
static long long next_seq = 1;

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

static bool has_opp_starved(const Car *opp_head) {
    for (const Car *c = opp_head; c != NULL; c = c->next) {
        if (c->opp_entered >= K_LIMIT) return true;
    }
    return false;
}

static void schedule(void) {
    if (on_bridge == 0) {
        cur_dir = 0;
        if (wait_N_head == NULL && wait_S_head == NULL) {
            return;
        } else if (wait_N_head != NULL && wait_S_head == NULL) {
            cur_dir = 'N';
        } else if (wait_S_head != NULL && wait_N_head == NULL) {
            cur_dir = 'S';
        } else {
            bool n_starved = has_opp_starved(wait_N_head);
            bool s_starved = has_opp_starved(wait_S_head);
            if (n_starved && !s_starved) cur_dir = 'N';
            else if (s_starved && !n_starved) cur_dir = 'S';
            else cur_dir = (wait_N_head->arr_seq < wait_S_head->arr_seq) ? 'N' : 'S';
        }
    }

    Car **same_head = (cur_dir == 'N') ? &wait_N_head : &wait_S_head;
    Car **same_tail = (cur_dir == 'N') ? &wait_N_tail : &wait_S_tail;
    Car *opp_head   = (cur_dir == 'N') ? wait_S_head  : wait_N_head;

    while (*same_head != NULL && cur_weight < W_MAX) {
        /* Regula f): oprim admisia pe sensul curent daca o masina din sens opus a atins limita K */
        if (on_bridge > 0 && has_opp_starved(opp_head)) break;

        Car *prev = NULL, *curr = *same_head;
        Car *chosen = NULL, *chosen_prev = NULL;
        bool blocked_by_P = false;

        while (curr != NULL) {
            if (cur_weight + curr->weight <= W_MAX) {
                chosen = curr;
                chosen_prev = prev;
                break;
            }
            /* Regula g): o masina care asteapta nu poate fi depasita de mai mult de P masini */
            if (curr->same_overtaken >= P_LIMIT) {
                blocked_by_P = true;
                break;
            }
            prev = curr;
            curr = curr->next;
        }

        if (blocked_by_P || chosen == NULL) break;

        remove_car(same_head, same_tail, chosen_prev, chosen);

        for (Car *c = opp_head; c != NULL; c = c->next) {
            c->opp_entered++;
        }
        for (Car *c = *same_head; c != NULL; c = c->next) {
            if (c->arr_seq < chosen->arr_seq) {
                c->same_overtaken++;
            }
        }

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
    c->arr_seq = next_seq++;
    c->opp_entered = 0;
    c->same_overtaken = 0;
    log_event(c, "REQ", cur_weight);
    if (c->dir == 'N') enqueue(&wait_N_head, &wait_N_tail, c);
    else enqueue(&wait_S_head, &wait_S_tail, c);
    schedule();
    sem_post(&mutex);

    sem_wait(&c->wake_sem);

    sleep_ms(c->cross_ms);

    sem_wait(&mutex);
    on_bridge--;
    cur_weight -= c->weight;
    log_event(c, "EXIT", cur_weight);
    schedule();
    sem_post(&mutex);

    return NULL;
}

int main(int argc, char **argv) {
    int num_cars = (argc > 1) ? atoi(argv[1]) : 60;
    if (num_cars < 50) num_cars = 60;
    const char *log_path = (argc > 2) ? argv[2] : "pod_linux.log";

    log_fp = fopen(log_path, "w");
    if (!log_fp) { perror("fopen"); return 1; }

    srand((unsigned int)time(NULL));
    clock_gettime(CLOCK_MONOTONIC, &t_start);
    sem_init(&mutex, 0, 1);

    Car *cars = calloc((size_t)num_cars, sizeof(Car));
    pthread_t *threads = calloc((size_t)num_cars, sizeof(pthread_t));

    for (int i = 0; i < num_cars; i++) {
        cars[i].id = i + 1;
        cars[i].dir = (rand() % 2 == 0) ? 'N' : 'S';
        cars[i].weight = (rand() % 3) + 1;
        cars[i].delay_ms = rand() % (num_cars * ARRIVAL_MS_PER_CAR);
        cars[i].cross_ms = 5 + (rand() % 20);
        sem_init(&cars[i].wake_sem, 0, 0);
        pthread_create(&threads[i], NULL, car_thread, &cars[i]);
    }

    for (int i = 0; i < num_cars; i++) {
        pthread_join(threads[i], NULL);
        sem_destroy(&cars[i].wake_sem);
    }

    sem_destroy(&mutex);
    fclose(log_fp);
    free(cars);
    free(threads);
    return 0;
}
