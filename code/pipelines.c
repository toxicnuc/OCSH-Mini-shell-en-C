#define _POSIX_C_SOURCE 200809L

/* partie Meriem Dallali */

#include "ocsh.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>


/* Chaque opérateur -> ouvre une nouvelle étape dans le tableau des commandes. */
static int analyser_commandes(Jeton jetons[], Commande commandes[], int *fond)
{
    int n = 0;
    int indice = 0;
    Commande *cmd = &commandes[0];

    for (int i = 0; jetons[i].type != FIN; i++) {
        int type = jetons[i].type;
        if (type == MOT) {
            cmd->args[n++] = jetons[i].texte;
        } else if (type == ENTREE || type == SORTIE || type == AJOUT) {
            if (jetons[++i].type != MOT)
                return -1;
            if (type == ENTREE && !cmd->entree) {
                cmd->entree = jetons[i].texte;
            } else if (type != ENTREE && !cmd->sortie) {
                cmd->sortie = jetons[i].texte;
                cmd->ajout = type == AJOUT;
            } else {
                return -1;
            }
        } else if (type == PIPE) {
            if (n == 0 || indice == MAX_COMMANDES - 1)
                return -1;
            cmd = &commandes[++indice];
            n = 0;
        } else if (type == FOND && jetons[i + 1].type == FIN) {
            *fond = 1;
        } else {
            return -1;
        }
    }
    return n > 0 ? indice + 1 : -1;
}

static void fermer_tubes(int tubes[][2], int nombre)
{
    for (int i = 0; i < nombre; i++) {
        close(tubes[i][0]);
        close(tubes[i][1]);
    }
}

static void executer_fils(Commande *cmd, int i, int n, int tubes[][2],
                         int fond, const sigset_t *masque)
{
    signal(SIGCHLD, SIG_DFL);
    signal(SIGINT, fond ? SIG_IGN : SIG_DFL);
    signal(SIGQUIT, fond ? SIG_IGN : SIG_DFL);
    if (fond && setpgid(0, 0) < 0) {
        perror("setpgid");
        _exit(1);
    }
    sigprocmask(SIG_SETMASK, masque, NULL);

    /* L'entrée vient du tube précédent, la sortie va au tube suivant. */
    if ((i > 0 && dup2(tubes[i - 1][0], STDIN_FILENO) < 0) ||
        (i < n - 1 && dup2(tubes[i][1], STDOUT_FILENO) < 0)) {
        perror("dup2");
        _exit(1);
    }
    fermer_tubes(tubes, n - 1);
    /* Par défaut, une commande de fond laisse le clavier au shell. */
    if (fond && i == 0 && !cmd->entree &&
        rediriger("/dev/null", STDIN_FILENO, O_RDONLY) < 0)
        _exit(1);
    if (appliquer_redirections(cmd) < 0)
        _exit(1);
    if (est_builtin(cmd->args[0])) {
        int code = builtin(cmd->args);
        if (fflush(stdout) == EOF)
            code = 1;
        _exit(code);
    }
    lancer(cmd->args);
}

static int executer_commandes(Commande commandes[], int n, int fond)
{
    int tubes[MAX_COMMANDES - 1][2];
    pid_t pids[MAX_COMMANDES];
    int lances = 0;
    int code = 1;

    /* Seule une commande intégrée au premier plan et sans pipe agit sur la session. */
    if (!fond && n == 1 && est_builtin(commandes[0].args[0]))
        return builtin_parent(&commandes[0]);

    sigset_t signaux, ancien_masque;
    sigemptyset(&signaux);
    sigaddset(&signaux, SIGINT);
    sigaddset(&signaux, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &signaux, &ancien_masque) < 0) {
        perror("sigprocmask");
        return 1;
    }
    if (fond) {
        int libres = 0;
        for (int i = 0; i < MAX_FOND; i++)
            libres += pids_fond[i] == 0;
        if (libres < n) {
            sigprocmask(SIG_SETMASK, &ancien_masque, NULL);
            fputs("ocsh : trop de processus en arrière-plan\n", stderr);
            return 1;
        }
    }
    for (int i = 0; i < n - 1; i++) {
        if (pipe(tubes[i]) < 0) {
            perror("pipe");
            fermer_tubes(tubes, i);
            sigprocmask(SIG_SETMASK, &ancien_masque, NULL);
            return 1;
        }
    }
    fflush(stdout);
    for (; lances < n; lances++) {
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            break;
        }
        if (pid == 0)
            executer_fils(&commandes[lances], lances, n, tubes, fond, &ancien_masque);
        pids[lances] = pid;
    }
    fermer_tubes(tubes, n - 1);
    if (fond) {
        /* SIGCHLD reste bloqué tant que les PID ne sont pas inscrits. */
        int place = 0;
        for (int i = 0; i < lances; i++) {
            while (pids_fond[place])
                place++;
            pids_fond[place++] = pids[i];
        }
    }
    sigprocmask(SIG_SETMASK, &ancien_masque, NULL);
    if (fond) {
        if (lances != n)
            return 1;
        dernier_fond = (long)pids[n - 1];
        printf("[fond] %ld\n", dernier_fond);
        fflush(stdout);
        return 0;
    }
    /* On attend tous les fils et on garde le statut de la dernière étape. */
    for (int i = 0; i < lances; i++)
        code = attendre(pids[i]);
    return lances == n ? code : 1;
}

int executer_ligne(const char *ligne)
{
    Jeton jetons[MAX_JETONS];
    Commande commandes[MAX_COMMANDES] = {0};

    if (lire_jetons(ligne, jetons) < 0) {
        dernier_code = interruption ? 130 : 2;
        return dernier_code;
    }
    if (jetons[0].type == FIN)
        return dernier_code;
    int fond = 0;
    int n = analyser_commandes(jetons, commandes, &fond);
    int code = 2;
    if (n < 0)
        fputs("ocsh : syntaxe de commande incorrecte\n", stderr);
    else
        code = executer_commandes(commandes, n, fond);
    liberer_jetons(jetons);
    dernier_code = interruption ? 130 : code;
    return dernier_code;
}
