/* Tool-shaped probe for the static-musl Linux personality: exercises the
 * syscall surface that `ls`, `mkdir`, `rmdir` and `grep` need (opendir/readdir,
 * mkdir, rmdir, stat, fopen/fgets over a file) via real musl libc calls.
 * Built and run by the Makefile `test-linux-tools` target. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <errno.h>

static int failures;

static void expect(int condition, const char *what)
{
	if (!condition) { printf("FAIL: %s\n", what); failures++; }
}

int main(void)
{
	/* mkdir + stat + rmdir (ls/mkdir/rmdir) */
	int made = mkdir("/tool-dir", 0755);
	expect(made == 0, "mkdir");
	struct stat info;
	expect(stat("/tool-dir", &info) == 0 && S_ISDIR(info.st_mode), "stat reports a directory");
	/* ls: enumerate the scratch directory */
	DIR *directory = opendir("/");
	expect(directory != NULL, "opendir");
	int entries = 0, saw_config = 0, saw_made = 0;
	if (directory)
	{
		struct dirent *entry;
		while ((entry = readdir(directory)) != NULL)
		{
			entries++;
			if (!strcmp(entry->d_name, "chat-config.txt")) saw_config = 1;
			if (!strcmp(entry->d_name, "tool-dir")) saw_made = 1;
		}
		closedir(directory);
	}
	expect(saw_config, "readdir sees chat-config.txt");
	expect(saw_made, "readdir sees the directory just created");
	expect(entries >= 3, "readdir returned at least . .. and one entry");
	int removed = rmdir("/tool-dir");
	expect(removed == 0, "rmdir");

	/* grep: open + read a file and match a line. */
	FILE *file = fopen("/linux-sample.txt", "r");
	expect(file != NULL, "fopen");
	int matched = 0;
	if (file)
	{
		char line[256];
		while (fgets(line, sizeof(line), file))
			if (strstr(line, "Linux")) matched = 1;
		fclose(file);
	}
	expect(matched, "fgets/strstr found a matching line");

	printf("tools probe: failures=%d\n", failures);
	return failures ? 1 : 0;
}
