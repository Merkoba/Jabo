/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "sound.h"

void sound_play(const char *file) {
	if (!file) {
		file = JABO_DATADIR "/capture.wav";
	}

	if (access(file, R_OK) != 0) {
		return;
	}

	pid_t pid = fork();

	if (pid < 0) {
		return;
	}

	if (pid == 0) {
		/* Fork again so the player outlives us without becoming a zombie. */
		if (fork() != 0) {
			_exit(0);
		}

		setsid();

		int null = open("/dev/null", O_RDWR);

		if (null >= 0) {
			dup2(null, STDIN_FILENO);
			dup2(null, STDOUT_FILENO);
			dup2(null, STDERR_FILENO);
		}

		execlp(JABO_PLAYER, JABO_PLAYER, file, (char *)NULL);
		_exit(127);
	}

	waitpid(pid, NULL, 0);
}
