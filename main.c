#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

enum { MAX_LINE = 100, MAX_TOKENS = (MAX_LINE + 1) / 2 };

typedef struct {
    char *argv[MAX_TOKENS + 1];
    const char *input_file;
    const char *output_file;
} command_t;

static int tokenize(char *line, char *tokens[])
{
    const char *whitespace = " \t\n\r\f\v";
    char *save = NULL;
    int count = 0;

    for (char *word = strtok_r(line, whitespace, &save); word != NULL;
         word = strtok_r(NULL, whitespace, &save)) {
        tokens[count++] = word;
    }
    return count;
}

static int is_operator(const char *token)
{
    return token[1] == '\0' && strchr("<>|", token[0]) != NULL;
}

static int parse_pipeline(char *tokens[], int count, command_t commands[])
{
    int stage = 0;
    int argc = 0;

    for (int i = 0; i < count; ++i) {
        command_t *command = &commands[stage];
        const char *token = tokens[i];

        if (!is_operator(token)) {
            command->argv[argc++] = tokens[i];
        } else if (token[0] == '|') {
            if (argc == 0)
                return 0;
            ++stage;
            argc = 0;
        } else {
            const char **file = token[0] == '<'
                ? &command->input_file : &command->output_file;
            if (*file != NULL || i + 1 == count || is_operator(tokens[i + 1]))
                return 0;
            *file = tokens[++i];
        }
    }

    return argc == 0 ? 0 : stage + 1;
}

static void child_error(const char *label)
{
    perror(label);
    _exit(1);
}

static void connect_fd(int source, int target)
{
    if (source >= 0 && source != target && dup2(source, target) == -1)
        child_error("dup2");
}

static void redirect_file(const char *path, int target, int flags)
{
    if (path == NULL)
        return;

    int fd = open(path, flags, 0666);
    if (fd == -1)
        child_error(path);
    connect_fd(fd, target);
    if (fd != target)
        close(fd);
}

static void close_extra_fds(void)
{
    DIR *directory = opendir("/proc/self/fd");
    if (directory == NULL)
        child_error("/proc/self/fd");
    int listing_fd = dirfd(directory);

    /* Include descriptors inherited by gshell as well as its own pipes. */
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            if (errno != 0)
                child_error("readdir");
            break;
        }
        char *end;
        long fd = strtol(entry->d_name, &end, 10);
        if (*end == '\0' && fd >= 3 && fd <= INT_MAX && fd != listing_fd)
            close((int)fd);
    }
    closedir(directory);
}

static pid_t run_command(const command_t *command, int input, int output)
{
    pid_t pid = fork();
    if (pid != 0) {
        if (pid == -1)
            perror("fork");
        return pid;
    }

    connect_fd(input, STDIN_FILENO);
    connect_fd(output, STDOUT_FILENO);
    redirect_file(command->input_file, STDIN_FILENO, O_RDONLY);
    redirect_file(command->output_file, STDOUT_FILENO,
                  O_WRONLY | O_CREAT | O_TRUNC);
    close_extra_fds();

    execve(command->argv[0], command->argv, environ);
    int status = errno == ENOENT ? 127 : 126;
    perror(command->argv[0]);
    _exit(status);
}

static void run_pipeline(const command_t commands[], int count)
{
    pid_t children[MAX_TOKENS];
    int exit_statuses[MAX_TOKENS];
    int started = 0;
    int input = -1;

    for (int i = 0; i < count; ++i) {
        int next[2] = { -1, -1 };
        if (i + 1 < count && pipe(next) == -1) {
            perror("pipe");
            break;
        }

        pid_t pid = run_command(&commands[i], input, next[1]);
        if (input != -1)
            close(input);
        if (next[1] != -1)
            close(next[1]);
        input = next[0];

        if (pid == -1)
            break;
        children[started++] = pid;
    }
    if (input != -1)
        close(input);

    for (int i = 0; i < started; ++i) {
        int status;
        pid_t result;
        do {
            result = waitpid(children[i], &status, 0);
        } while (result == -1 && errno == EINTR);

        if (result == -1) {
            perror("waitpid");
            exit_statuses[i] = 1;
        } else if (WIFEXITED(status)) {
            exit_statuses[i] = WEXITSTATUS(status);
        } else {
            exit_statuses[i] = 128 + WTERMSIG(status);
        }
    }

    for (int i = 0; i < started; ++i)
        printf("exit status: %d\n", exit_statuses[i]);
}

static void parse_and_run_command(char *line)
{
    char *tokens[MAX_TOKENS];
    int count = tokenize(line, tokens);
    if (count == 1 && strcmp(tokens[0], "exit") == 0)
        exit(0);

    command_t commands[MAX_TOKENS] = {0};
    int stages = parse_pipeline(tokens, count, commands);
    if (stages == 0) {
        fprintf(stderr, "Invalid command\n");
        return;
    }
    run_pipeline(commands, stages);
}

int main(void)
{
    char line[MAX_LINE + 2];
    setvbuf(stdin, NULL, _IONBF, 0);
    for (;;) {
        fputs("> ", stdout);
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL)
            break;

        size_t length = strlen(line);
        if (length > 0 && line[length - 1] == '\n') {
            line[length - 1] = '\0';
        } else if (length > MAX_LINE) {
            int ch;
            while ((ch = getchar()) != '\n' && ch != EOF)
                ;
            fprintf(stderr, "Invalid command\n");
            continue;
        }
        parse_and_run_command(line);
    }
    return 0;
}
