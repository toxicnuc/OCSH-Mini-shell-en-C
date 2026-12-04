#define _POSIX_C_SOURCE 200809L

#include "ocsh.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* Partie 1 - Achraf Marouane : signaux, historique et commandes intégrées. */

int termine;
int dernier_code;
long dernier_fond;
volatile sig_atomic_t interruption;
volatile sig_atomic_t pids_fond[MAX_FOND];
char *historique[MAX_HISTORIQUE];
int total_historique;
unsigned long numero_historique = 1;

static void interrompre(int signal_recu)
{
    (void)signal_recu;
    /* La boucle principale traite Ctrl+C au retour du gestionnaire. */
    interruption = 1;
}

/* On récupère les fils d'arrière-plan terminés sans attendre les autres. */
static void recuperer_fond(int signal_recu)
{
    (void)signal_recu;
    int erreur = errno;

    for (int i = 0; i < MAX_FOND; i++) {
        pid_t pid = pids_fond[i];
        if (pid > 0) {
            pid_t resultat;
            do {
                resultat = waitpid(pid, NULL, WNOHANG);
            } while (resultat < 0 && errno == EINTR);
            if (resultat == pid)
                pids_fond[i] = 0;
        }
    }
    errno = erreur;
}

int installer_signaux(void)
{
    struct sigaction action = {0};
    sigemptyset(&action.sa_mask);
    action.sa_handler = interrompre;
    if (sigaction(SIGINT, &action, NULL) < 0)
        return -1;
    action.sa_handler = recuperer_fond;
    action.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    if (sigaction(SIGCHLD, &action, NULL) < 0)
        return -1;
    action.sa_handler = SIG_IGN;
    action.sa_flags = 0;
    if (sigaction(SIGQUIT, &action, NULL) < 0)
        return -1;
    return sigaction(SIGTSTP, &action, NULL);
}

const char *commandes_internes[] = {
    "go", "quit", "path", "say", "info", "past", "osinfo", "export"
};

const char *alias[][2] = {
    {"list", "ls"}, {"show", "cat"}, {"copy", "cp"}, {"move", "mv"},
    {"del", "rm"}, {"newdir", "mkdir"}, {"newfile", "touch"}
};

void memoriser(const char *ligne)
{
    if (!ligne[strspn(ligne, " \t")])
        return;
    char *copie = strdup(ligne);
    if (!copie) {
        perror("historique");
        return;
    }
    if (total_historique == MAX_HISTORIQUE) {
        /* Le numéro de départ avance quand la plus ancienne ligne disparaît. */
        free(historique[0]);
        for (int i = 1; i < total_historique; i++)
            historique[i - 1] = historique[i];
        total_historique--;
        numero_historique++;
    }
    historique[total_historique++] = copie;
}

static int exporter(char **args)
{
    if (!args[1]) {
        fputs("export : utilisez export NOM=valeur\n", stderr);
        return 1;
    }
    for (int i = 1; args[i]; i++) {
        char *nom = args[i];
        char *egal = strchr(nom, '=');
        size_t n = egal ? (size_t)(egal - nom) : strlen(nom);
        if (!nom_valide(nom, n)) {
            fprintf(stderr, "export : nom incorrect : %s\n", nom);
            return 1;
        }
        if (egal)
            *egal = '\0';
        int code = 0;
        /* Les prochains processus fils hériteront de cette variable. */
        if (egal || !getenv(nom))
            code = setenv(nom, egal ? egal + 1 : "", 1);
        if (code < 0)
            perror("export");
        if (egal)
            *egal = '=';
        if (code < 0)
            return 1;
    }
    return 0;
}

int builtin(char **args)
{
    char *nom = args[0];

    if (strcmp(nom, "quit") == 0) {
        long code = dernier_code;
        if (args[1]) {
            char *fin;
            errno = 0;
            code = strtol(args[1], &fin, 10);
            if (args[2] || fin == args[1] || *fin || errno || code < 0 || code > 255) {
                fputs("quit : un code entre 0 et 255 est attendu\n", stderr);
                return 2;
            }
        }
        termine = 1;
        return (int)code;
    } else if (strcmp(nom, "go") == 0) {
        const char *dossier = args[1] ? args[1] : getenv("HOME");
        if (args[1] && args[2]) {
            fputs("go : un seul dossier attendu\n", stderr);
            return 1;
        }
        if (!dossier) {
            fputs("go : HOME est absent\n", stderr);
            return 1;
        }
        if (chdir(dossier) < 0) {
            perror("go");
            return 1;
        }
    } else if (strcmp(nom, "path") == 0) {
        char dossier[4096];
        if (!getcwd(dossier, sizeof dossier)) {
            perror("path");
            return 1;
        }
        puts(dossier);
    } else if (strcmp(nom, "say") == 0) {
        int i = 1;
        int saut = !args[i] || strcmp(args[i], "-n") != 0;
        if (!saut)
            i++;
        for (; args[i]; i++) {
            fputs(args[i], stdout);
            if (args[i + 1])
                putchar(' ');
        }
        if (saut)
            putchar('\n');
    } else if (strcmp(nom, "info") == 0) {
        puts("Commandes : go, quit, path, say, info, past, osinfo, export\n"
             "Alias : list, show, copy, move, del, newdir, newfile\n"
             "Opérateurs : >  >>  <  ->  &  ;\n"
             "Tab : compléter. Flèches haut/bas : historique.");
    } else if (strcmp(nom, "past") == 0) {
        for (int i = 0; i < total_historique; i++)
            printf("%lu  %s\n", numero_historique + (unsigned long)i, historique[i]);
    } else if (strcmp(nom, "osinfo") == 0) {
        puts("Systèmes d’Exploitation –- UIR/ESIN");
    } else if (strcmp(nom, "export") == 0) {
        return exporter(args);
    } else {
        return -1;
    }
    return 0;
}

int est_builtin(const char *nom)
{
    for (size_t i = 0; i < sizeof commandes_internes / sizeof commandes_internes[0]; i++) {
        if (strcmp(nom, commandes_internes[i]) == 0)
            return 1;
    }
    return 0;
}
