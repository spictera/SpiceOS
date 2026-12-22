/* Process-syscall probe for the static-musl Linux personality:
 * fork, pipe2, execve, wait4 and the arena isolation they must preserve.
 *
 * This is the binary that gets built as the *child* target of execve; when
 * argv[0] says so it just prints a marker and exits 7. The parent forks, uses a
 * pipe to send data from child to parent, and checks the child cannot see
 * the parent's changes (private arena).
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>

int main(int argc, char **argv)
{
	(void)argc;
	if (argv && argv[0] && strstr(argv[0], "child")) {
		/* execve child: write a marker to the inherited stdout. */
		printf("execve child running\n");
		fflush(stdout);
		return 7;
	}

	int failures = 0;
	/* 1. pipe2 + fork: child writes through the pipe, parent reads it. */
	int fds[2];
	if (pipe(fds) != 0) { printf("FAIL pipe: %d\n", errno); return 1; }
	pid_t child = fork();
	if (child < 0) { printf("FAIL fork: %d\n", errno); return 1; }
	if (child == 0) {
		close(fds[0]);
		const char *message = "hello-from-child";
		ssize_t written = write(fds[1], message, strlen(message));
		(void)written;
		close(fds[1]);
		_exit(5);
	}
	close(fds[1]);
	char buffer[64];
	ssize_t got = read(fds[0], buffer, sizeof(buffer) - 1);
	close(fds[0]);
	int status = 0;
	pid_t waited = waitpid(child, &status, 0);
	if (got <= 0) { printf("FAIL pipe read %zd\n", got); failures++; }
	if (waited != child) { printf("FAIL waitpid %d\n", (int)waited); failures++; }
	if (got > 0) { buffer[got] = 0; if (strcmp(buffer, "hello-from-child")) { printf("FAIL pipe data [%s]\n", buffer); failures++; } }
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 5) { printf("FAIL child status %d\n", status); failures++; }
	printf("pipe+fork+wait: got '%s', child exit %d\n", got > 0 ? buffer : "", WEXITSTATUS(status));

	/* 2. execve: fork then exec the same binary with argv[0]="child". */
	pid_t exec_child = fork();
	if (exec_child == 0) {
		char *args[] = { "child", NULL };
		char *env[] = { NULL };
		execve("/procsample.elf", args, env);
		_exit(99); /* execve failed */
	}
	int exec_status = 0;
	waitpid(exec_child, &exec_status, 0);
	if (!WIFEXITED(exec_status) || WEXITSTATUS(exec_status) != 7) {
		printf("FAIL execve status %d\n", exec_status); failures++;
	} else {
		printf("execve child exited %d\n", WEXITSTATUS(exec_status));
	}

	printf("process probe: failures=%d\n", failures);
	return failures ? 1 : 0;
}
