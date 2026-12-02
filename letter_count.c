#include <pthread.h>
#include <stdlib.h>

#include "letter_count.h"

/** Returns 0 for 'a' through 25 for 'z', or -1 for any other character */
static int letter_to_index(char c) {
    if (c < 'a' || c > 'z')
        return -1;
    return c - 'a';
}

void count_letters_unthreaded(int *counts, char *letters, int num_chars) {
    for (int i = 0; i < num_chars; i++) {
        int index = letter_to_index(letters[i]);
        if (index != -1)
            counts[index]++;
    }
}

/* Split the input and keep the shared mutex alive until all threads finish. */
void count_letters_threaded(int *counts, char *letters, int num_chars, int num_threads) {
    if (num_chars <= 0)
        return;
    if (num_threads <= 0) {
        count_letters_unthreaded(counts, letters, num_chars);
        return;
    }

    pthread_t *threads = calloc(num_threads, sizeof *threads);
    tally_arg *args = calloc(num_threads, sizeof *args);
    pthread_mutex_t lock;

    if (threads == NULL || args == NULL || pthread_mutex_init(&lock, NULL) != 0) {
        free(args);
        free(threads);
        count_letters_unthreaded(counts, letters, num_chars);
        return;
    }

    // The first num_chars % num_threads parts get one extra character.
    int part_size = num_chars / num_threads;
    int extra = num_chars % num_threads;
    int start = 0;
    int started = 0;
    for (; started < num_threads; started++) {
        int end = start + part_size + (started < extra);
        args[started] = (tally_arg){
            .counts = counts,
            .letters = letters,
            .start = start,
            .end = end,
            .lock = &lock,
        };
        if (pthread_create(&threads[started], NULL, threaded_tally, &args[started]) != 0)
            break;
        start = end;
    }

    for (int i = 0; i < started; i++)
        pthread_join(threads[i], NULL);

    pthread_mutex_destroy(&lock);
    free(args);
    free(threads);

    // If thread creation failed, count the remaining input after joining.
    if (start < num_chars)
        count_letters_unthreaded(counts, letters + start, num_chars - start);
}

void *threaded_tally(void *argument) {
    tally_arg *arg = argument;
    int local_counts[26] = {0};

    for (int i = arg->start; i < arg->end; i++) {
        int index = letter_to_index(arg->letters[i]);
        if (index != -1)
            local_counts[index]++;
    }

    pthread_mutex_lock(arg->lock);
    for (int i = 0; i < 26; i++)
        arg->counts[i] += local_counts[i];
    pthread_mutex_unlock(arg->lock);
    return NULL;
}
