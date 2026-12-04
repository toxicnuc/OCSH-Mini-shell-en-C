#define _POSIX_C_SOURCE 200809L

#include "ocsh.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

/* Partie 4 - DALLALI Meriem : complétion, saisie au terminal et boucle principale. */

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
