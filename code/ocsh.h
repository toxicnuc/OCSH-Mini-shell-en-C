#ifndef OCSH_H
#define OCSH_H

#include <stddef.h>
#include <signal.h>

#define MAX_JETONS 128
#define MAX_MOT 16384
#define MAX_COMMANDES 16

enum { FIN, MOT, ENTREE, SORTIE, AJOUT, PIPE, FOND };

typedef struct {
    int type;
    char *texte;
} Jeton;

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

#endif
