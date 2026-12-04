#ifndef OCSH_H
#define OCSH_H

#include <stddef.h>
#include <signal.h>
#include <sys/types.h>

#define MAX_JETONS 128
#define MAX_MOT 16384
#define MAX_COMMANDES 16
#define MAX_FOND 128
#define MAX_HISTORIQUE 100

enum { FIN, MOT, ENTREE, SORTIE, AJOUT, PIPE, FOND };

typedef struct {
    int type;
    char *texte;
} Jeton;

typedef struct {
    char *args[MAX_JETONS];
    const char *entree;
    const char *sortie;
    int ajout;
} Commande;

int installer_signaux(void);
void memoriser(const char *ligne);
int builtin(char **args);
int est_builtin(const char *nom);
int attendre(pid_t pid);
void lancer(char **args);
int rediriger(const char *fichier, int cible, int mode);
int appliquer_redirections(const Commande *cmd);
int builtin_parent(Commande *cmd);

int lire_jetons(const char *ligne, Jeton jetons[]);
void liberer_jetons(Jeton jetons[]);
int nom_valide(const char *nom, size_t taille);
int executer_ligne(const char *ligne);
int executer_suite(const char *ligne);
int executer_script(const char *chemin, int facultatif);
int substituer(const char *ligne, char resultat[]);
const char *fin_instruction(const char *ligne);

extern int dernier_code;
extern int termine;
extern volatile sig_atomic_t interruption;
extern long dernier_fond;

extern volatile sig_atomic_t pids_fond[MAX_FOND];
extern char *historique[MAX_HISTORIQUE];
extern int total_historique;
extern unsigned long numero_historique;
extern const char *commandes_internes[8];
extern const char *alias[7][2];

#endif
