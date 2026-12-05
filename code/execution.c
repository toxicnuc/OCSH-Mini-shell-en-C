#define _POSIX_C_SOURCE 200809L
//partit MOUAD NEJMI
#include "ocsh.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>


int attendre(pid_t pid)
{
    int code;
    while (waitpid(pid, &code, 0) < 0) {
        if (errno != EINTR) {
            perror("waitpid");
            return 1;
        }
    }
    if (WIFEXITED(code))
        return WEXITSTATUS(code);
    /* Un arrêt par signal donne 128 + le numéro du signal, comme 130 pour Ctrl+C. */
    if (WIFSIGNALED(code))
        return 128 + WTERMSIG(code);
    return 1;
}

int substituer(const char *ligne, char resultat[])
{
    int tube[2];
    if (pipe(tube) < 0) {
        perror("pipe");
        return -1;
    }
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(tube[0]);
        close(tube[1]);
        return -1;
    }
    if (pid == 0) {
        close(tube[0]);
        if (dup2(tube[1], STDOUT_FILENO) < 0) {
            perror("dup2");
            _exit(1);
        }
        close(tube[1]);
        for (int i = 0; i < MAX_FOND; i++)
            pids_fond[i] = 0;
        int code = executer_suite(ligne);
        if (fflush(stdout) == EOF)
            code = 1;
        _exit(code);
    }
    close(tube[1]);
    char tampon[1024];
    size_t n = 0;
    int erreur = 0;
    /* Il faut lire le tube avant waitpid : le fils pourrait le remplir. */
    while (!interruption) {
        ssize_t lus = read(tube[0], tampon, sizeof tampon);
        if (lus < 0 && errno == EINTR)
            continue;
        if (lus <= 0) {
            if (lus < 0) {
                perror("read");
                erreur = 1;
            }
            break;
        }
        for (ssize_t i = 0; i < lus; i++) {
            if (!tampon[i])
                continue;
            if (n == MAX_MOT - 1) {
                erreur = 1;
                fputs("ocsh : résultat de substitution trop long\n", stderr);
                break;
            }
            resultat[n++] = tampon[i];
        }
        if (erreur)
            break;
    }
    close(tube[0]);
    attendre(pid);
    while (n && resultat[n - 1] == '\n')
        n--;
    resultat[n] = '\0';
    return erreur || interruption ? -1 : 0;
}

void lancer(char **args)
{
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; i++) {
        if (strcmp(args[0], alias[i][0]) == 0) {
            args[0] = (char *)alias[i][1];
            break;
        }
    }
    execvp(args[0], args);
    /* execvp revient seulement si le lancement échoue. */
    int code = errno == ENOENT ? 127 : 126;
    perror(args[0]);
    _exit(code);
}

int rediriger(const char *fichier, int cible, int mode)
{
    int fd = open(fichier, mode, 0666);
    if (fd < 0) {
        perror(fichier);
        return -1;
    }
    if (fd != cible) {
        int resultat = dup2(fd, cible);
        close(fd);
        if (resultat < 0) {
            perror("dup2");
            return -1;
        }
    }
    return 0;
}

int appliquer_redirections(const Commande *cmd)
{
    if (cmd->entree && rediriger(cmd->entree, STDIN_FILENO, O_RDONLY) < 0)
        return -1;
    if (cmd->sortie) {
        int mode = O_WRONLY | O_CREAT | (cmd->ajout ? O_APPEND : O_TRUNC);
        if (rediriger(cmd->sortie, STDOUT_FILENO, mode) < 0)
            return -1;
    }
    return 0;
}

int builtin_parent(Commande *cmd)
{
    int entree = -1;
    int sortie = -1;
    int code = 1;

    if (!cmd->entree && !cmd->sortie)
        return builtin(cmd->args);
    fflush(stdout);
    /* On conserve le clavier et l'écran pour la commande suivante. */
    if (cmd->entree)
        entree = dup(STDIN_FILENO);
    if (cmd->sortie)
        sortie = dup(STDOUT_FILENO);
    if ((cmd->entree && entree < 0) || (cmd->sortie && sortie < 0)) {
        perror("dup");
    } else if (appliquer_redirections(cmd) == 0) {
        code = builtin(cmd->args);
        if (fflush(stdout) == EOF) {
            perror("stdout");
            code = 1;
        }
    }
    if (entree >= 0) {
        dup2(entree, STDIN_FILENO);
        close(entree);
    }
    if (sortie >= 0) {
        dup2(sortie, STDOUT_FILENO);
        close(sortie);
        clearerr(stdout);
    }
    return code;
}
