#define _POSIX_C_SOURCE 200809L

#include "ocsh.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define MAX_FOND 128
#define MAX_HISTORIQUE 100

int termine;
int dernier_code;
long dernier_fond;
volatile sig_atomic_t interruption;
static volatile sig_atomic_t pids_fond[MAX_FOND];
static char *historique[MAX_HISTORIQUE];
static int total_historique;
static unsigned long numero_historique = 1;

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

static int installer_signaux(void)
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

typedef struct {
    char *args[MAX_JETONS];
    const char *entree;
    const char *sortie;
    int ajout;
} Commande;

static const char *commandes_internes[] = {
    "go", "quit", "path", "say", "info", "past", "osinfo", "export"
};

static const char *alias[][2] = {
    {"list", "ls"}, {"show", "cat"}, {"copy", "cp"}, {"move", "mv"},
    {"del", "rm"}, {"newdir", "mkdir"}, {"newfile", "touch"}
};

static void memoriser(const char *ligne)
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

static int builtin(char **args)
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

static int est_builtin(const char *nom)
{
    for (size_t i = 0; i < sizeof commandes_internes / sizeof commandes_internes[0]; i++) {
        if (strcmp(nom, commandes_internes[i]) == 0)
            return 1;
    }
    return 0;
}

static int attendre(pid_t pid)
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

static void lancer(char **args)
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

static int rediriger(const char *fichier, int cible, int mode)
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

static int appliquer_redirections(const Commande *cmd)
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

static int builtin_parent(Commande *cmd)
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

typedef struct {
    char texte[MAX_MOT];
    int trouve;
    int unique;
    int dossier;
} Completion;

static void proposer(Completion *c, const char *nom, const char *prefixe, int dossier)
{
    if (strncmp(nom, prefixe, strlen(prefixe)) != 0 || strlen(nom) >= MAX_MOT ||
        strpbrk(nom, "\r\n"))
        return;
    if (!c->trouve) {
        strcpy(c->texte, nom);
        c->trouve = c->unique = 1;
        c->dossier = dossier;
    } else {
        if (strcmp(c->texte, nom) != 0 || c->dossier != dossier)
            c->unique = 0;
        /* Si plusieurs noms conviennent, Tab complète leur préfixe commun. */
        size_t i = 0;
        while (c->texte[i] && c->texte[i] == nom[i])
            i++;
        c->texte[i] = '\0';
    }
}

static void chercher_dans(Completion *c, const char *dossier, const char *prefixe, int executable)
{
    DIR *dir = opendir(*dossier ? dossier : ".");
    if (!dir)
        return;
    struct dirent *entree;
    size_t n = strlen(prefixe);
    while ((entree = readdir(dir))) {
        const char *nom = entree->d_name;
        if ((*nom == '.' && *prefixe != '.') || strncmp(nom, prefixe, n) != 0)
            continue;
        struct stat etat;
        int fd = dirfd(dir);
        int sous_dossier = fstatat(fd, nom, &etat, 0) == 0 && S_ISDIR(etat.st_mode);
        if (!executable || (!sous_dossier && faccessat(fd, nom, X_OK, 0) == 0))
            proposer(c, nom, prefixe, sous_dossier);
    }
    closedir(dir);
}

static void completer_commande(Completion *c, const char *prefixe)
{
    for (size_t i = 0; i < sizeof commandes_internes / sizeof commandes_internes[0]; i++)
        proposer(c, commandes_internes[i], prefixe, 0);
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; i++)
        proposer(c, alias[i][0], prefixe, 0);

    const char *path = getenv("PATH");
    if (!path)
        path = "/bin:/usr/bin";
    for (const char *p = path; p;) {
        size_t n = strcspn(p, ":");
        char dossier[MAX_MOT];
        if (n < sizeof dossier) {
            memcpy(dossier, p, n);
            dossier[n] = '\0';
            chercher_dans(c, dossier, prefixe, 1);
        }
        p = p[n] ? p + n + 1 : NULL;
    }
}

static size_t completer(char ligne[], size_t n)
{
    size_t debut = n;
    while (debut && !strchr(" \t;<>", ligne[debut - 1]))
        debut--;
    size_t avant = debut;
    while (avant && isspace((unsigned char)ligne[avant - 1]))
        avant--;
    int commande = avant == 0 || ligne[avant - 1] == ';' ||
                   (avant >= 2 && ligne[avant - 2] == '-' && ligne[avant - 1] == '>');
    const char *mot = ligne + debut;
    if (strpbrk(mot, "\\\"'$#\x60"))
        return n;

    Completion choix = {0};
    size_t base = debut;
    for (size_t i = debut; i < n; i++) {
        if (ligne[i] == '/')
            base = i + 1;
    }
    const char *prefixe = ligne + base;
    if (base > debut) {
        char dossier[MAX_MOT];
        size_t longueur = base - debut;
        memcpy(dossier, mot, longueur);
        dossier[longueur] = '\0';
        chercher_dans(&choix, dossier, prefixe, 0);
    } else if (commande) {
        completer_commande(&choix, prefixe);
    } else {
        chercher_dans(&choix, ".", prefixe, 0);
    }
    if (!choix.trouve)
        return n;
    size_t prefixe_n = strlen(prefixe);
    for (const char *p = choix.texte + prefixe_n; *p && n < MAX_MOT - 2; p++) {
        if (strchr(" \t<>;&\\\"'#$\x60", *p))
            ligne[n++] = '\\';
        ligne[n++] = *p;
    }
    if (choix.unique && n < MAX_MOT - 1)
        ligne[n++] = choix.dossier ? '/' : ' ';
    ligne[n] = '\0';
    return n;
}

static int fleche(void)
{
    struct pollfd clavier = {STDIN_FILENO, POLLIN, 0};
    unsigned char c;
    if (poll(&clavier, 1, 60) <= 0 || read(STDIN_FILENO, &c, 1) != 1 ||
        (c != '[' && c != 'O'))
        return 0;
    do {
        if (poll(&clavier, 1, 60) <= 0 || read(STDIN_FILENO, &c, 1) != 1)
            return 0;
    } while (c < '@');
    return c;
}

static ssize_t lire_terminal(char ligne[])
{
    struct termios normal, edition;
    if (tcgetattr(STDIN_FILENO, &normal) < 0) {
        perror("tcgetattr");
        return -1;
    }
    edition = normal;
    /* On lit chaque touche aussitôt et le shell gère l'affichage. */
    edition.c_lflag &= ~(ICANON | ECHO);
    edition.c_cc[VMIN] = 1;
    edition.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &edition) < 0) {
        perror("tcsetattr");
        return -1;
    }

    size_t n = 0;
    ssize_t resultat = -1;
    int indice = total_historique;
    char brouillon[MAX_MOT] = "";
    ligne[0] = '\0';
    fputs("ocsh> ", stdout);
    fflush(stdout);
    while (!interruption) {
        unsigned char c;
        if (read(STDIN_FILENO, &c, 1) != 1)
            break;
        if (c == '\n' || c == '\r') {
            resultat = (ssize_t)n;
            break;
        }
        if (c == 4 && n == 0)
            break;
        if (c == '\t') {
            size_t avant = n;
            n = completer(ligne, n);
            if (n == avant) {
                putchar('\a');
                fflush(stdout);
                continue;
            }
        } else if (c == 27) {
            int sens = fleche();
            if (sens == 'A' && indice > 0) {
                if (indice == total_historique)
                    strcpy(brouillon, ligne);
                indice--;
            } else if (sens == 'B' && indice < total_historique) {
                indice++;
            } else {
                continue;
            }
            strcpy(ligne, indice == total_historique ? brouillon : historique[indice]);
            n = strlen(ligne);
        } else if (c == 127 || c == 8) {
            if (n) {
                do {
                    n--;
                } while (n && ((unsigned char)ligne[n] & 0xc0) == 0x80);
                ligne[n] = '\0';
            }
        } else if (c == 21) {
            n = 0;
            ligne[n] = '\0';
        } else {
            if (c >= 32 && n < MAX_MOT - 1) {
                ligne[n++] = (char)c;
                ligne[n] = '\0';
                putchar(c);
                fflush(stdout);
            }
            continue;
        }
        printf("\r\033[Kocsh> %s", ligne);
        fflush(stdout);
    }
    /* On rétablit le terminal avant de lancer une commande. */
    while (tcsetattr(STDIN_FILENO, TCSANOW, &normal) < 0) {
        if (errno != EINTR) {
            perror("tcsetattr");
            break;
        }
    }
    putchar('\n');
    return resultat;
}

int main(int argc, char *argv[])
{
    char *ligne = NULL;
    char texte[MAX_MOT] = "";
    size_t taille = 0;
    int interactif = isatty(STDIN_FILENO);

    if (argc > 2) {
        fprintf(stderr, "Utilisation : %s [script.ocsh]\n", argv[0]);
        return 2;
    }
    if (installer_signaux() < 0) {
        perror("sigaction");
        return 1;
    }
    if (argc == 2)
        return executer_script(argv[1], 0);

    setvbuf(stdin, NULL, _IONBF, 0);
    const char *home = getenv("HOME");
    /* Le profil interactif est chargé avant le premier prompt. */
    if (interactif && home && *home) {
        char rc[MAX_MOT];
        int n = snprintf(rc, sizeof rc, "%s/.ocshrc", home);
        if (n < 0 || (size_t)n >= sizeof rc)
            fputs("ocsh : chemin du fichier .ocshrc trop long\n", stderr);
        else
            executer_script(rc, 1);
    }
    while (!termine) {
        ssize_t lus;
        if (interactif) {
            lus = lire_terminal(texte);
            if (interruption) {
                interruption = 0;
                dernier_code = 130;
                continue;
            }
        } else {
            lus = getline(&ligne, &taille, stdin);
        }
        if (lus < 0) {
            if (interruption)
                dernier_code = 130;
            break;
        }
        if (interactif) {
            memoriser(texte);
            executer_suite(texte);
        } else {
            executer_suite(ligne);
        }
        if (interruption) {
            interruption = 0;
            dernier_code = 130;
            if (interactif)
                putchar('\n');
            else
                break;
        }
    }
    free(ligne);
    for (int i = 0; i < total_historique; i++)
        free(historique[i]);
    return dernier_code;
}
