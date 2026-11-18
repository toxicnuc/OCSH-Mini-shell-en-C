#define _POSIX_C_SOURCE 200809L

#include "ocsh.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INSTRUCTIONS 512

enum { SIMPLE, SI, POUR, TANT_QUE, ALORS, SINON, FIN_SI, FAIRE, FIN_BOUCLE };

typedef struct {
    char *texte;
    int ligne;
    int type;
    int autre;
    int fin;
} Instruction;

typedef struct {
    Instruction instructions[MAX_INSTRUCTIONS];
    int nombre;
    const char *source;
} Programme;

static const char *mots_cles[] = {
    "", "if", "for", "while", "then", "else", "fi", "do", "done"
};

static const char *sauter_espaces(const char *p)
{
    while (isspace((unsigned char)*p))
        p++;
    return p;
}

static int erreur_script(const Programme *prog, int ligne, const char *message)
{
    fprintf(stderr, "%s:%d : %s\n", prog->source, ligne, message);
    return -1;
}

static int ajouter(Programme *prog, int ligne, int type, const char *texte, size_t n)
{
    if (prog->nombre == MAX_INSTRUCTIONS)
        return erreur_script(prog, ligne, "trop d'instructions");
    char *copie = strndup(texte, n);
    if (!copie) {
        perror("strndup");
        return -1;
    }
    prog->instructions[prog->nombre++] = (Instruction){copie, ligne, type, 0, 0};
    return 0;
}

static int charger_ligne(Programme *prog, const char *p, int ligne)
{
    while (*p) {
        p = sauter_espaces(p);
        const char *fin = fin_instruction(p);
        if (!fin)
            return erreur_script(prog, ligne, "guillemet ou substitution non fermé");
        const char *dernier = fin;
        while (dernier > p && isspace((unsigned char)dernier[-1]))
            dernier--;
        if (dernier > p) {
            int type = SIMPLE;
            size_t cle = strcspn(p, " \t\r\n;");
            for (int i = SI; i <= FIN_BOUCLE; i++) {
                if (strlen(mots_cles[i]) == cle && strncmp(p, mots_cles[i], cle) == 0) {
                    type = i;
                    break;
                }
            }
            if (type == ALORS || type == SINON || type == FAIRE) {
                if (ajouter(prog, ligne, type, p, cle) < 0)
                    return -1;
                const char *suite = sauter_espaces(p + cle);
                if (suite < dernier) {
                    p = suite;
                    continue;
                }
            } else {
                const char *fin_texte = type == SIMPLE ? fin : dernier;
                while (fin_texte > p && (fin_texte[-1] == '\n' || fin_texte[-1] == '\r'))
                    fin_texte--;
                if (ajouter(prog, ligne, type, p, (size_t)(fin_texte - p)) < 0)
                    return -1;
            }
        }
        if (*fin != ';')
            break;
        p = fin + 1;
    }
    return 0;
}

static const char *condition(const Instruction *inst)
{
    return sauter_espaces(inst->texte + strlen(mots_cles[inst->type]));
}

static int marqueur(Programme *prog, int i, int type)
{
    return i < prog->nombre && prog->instructions[i].type == type &&
           !*condition(&prog->instructions[i]);
}

static int lier_blocs(Programme *prog, int i, int niveau)
{
    for (; i < prog->nombre; i++) {
        Instruction *inst = &prog->instructions[i];
        if (inst->type == SIMPLE)
            continue;
        if (inst->type >= ALORS)
            break;
        if (niveau == 16)
            return erreur_script(prog, inst->ligne, "trop de blocs imbriqués");
        if (!*condition(inst))
            return erreur_script(prog, inst->ligne, "condition ou liste manquante");
        int premier = inst->type == SI ? ALORS : FAIRE;
        if (!marqueur(prog, i + 1, premier))
            return erreur_script(prog, inst->ligne, inst->type == SI ? "then attendu" : "do attendu");
        int fin = lier_blocs(prog, i + 2, niveau + 1);
        if (fin < 0)
            return -1;
        if (inst->type == SI && marqueur(prog, fin, SINON)) {
            inst->autre = fin;
            fin = lier_blocs(prog, fin + 1, niveau + 1);
            if (fin < 0)
                return -1;
        }
        int dernier = inst->type == SI ? FIN_SI : FIN_BOUCLE;
        if (!marqueur(prog, fin, dernier))
            return erreur_script(prog, inst->ligne, inst->type == SI ? "fi attendu" : "done attendu");
        inst->fin = fin;
        i = fin;
    }
    return i;
}

static void executer_bloc(Programme *prog, int debut, int fin);

static void boucle_pour(Programme *prog, int indice)
{
    Instruction *inst = &prog->instructions[indice];
    Jeton jetons[MAX_JETONS];
    if (lire_jetons(condition(inst), jetons) < 0) {
        dernier_code = 2;
        return;
    }
    if (jetons[0].type != MOT || jetons[1].type != MOT ||
        strcmp(jetons[1].texte, "in") != 0 ||
        !nom_valide(jetons[0].texte, strlen(jetons[0].texte))) {
        erreur_script(prog, inst->ligne, "forme attendue : for NOM in liste");
        dernier_code = 2;
    } else {
        int i = 2;
        while (jetons[i].type == MOT)
            i++;
        if (jetons[i].type != FIN) {
            erreur_script(prog, inst->ligne, "liste du for incorrecte");
            dernier_code = 2;
        } else {
            dernier_code = 0;
            for (i = 2; jetons[i].type != FIN && !termine && !interruption; i++) {
                if (setenv(jetons[0].texte, jetons[i].texte, 1) < 0) {
                    perror("for");
                    dernier_code = 1;
                    break;
                }
                executer_bloc(prog, indice + 2, inst->fin);
            }
        }
    }
    liberer_jetons(jetons);
}

static void executer_bloc(Programme *prog, int debut, int fin)
{
    for (int i = debut; i < fin && !termine && !interruption; i++) {
        Instruction *inst = &prog->instructions[i];
        if (inst->type == SIMPLE) {
            executer_ligne(inst->texte);
            continue;
        }
        if (inst->type == SI) {
            int code = executer_ligne(condition(inst));
            if (termine || interruption)
                return;
            dernier_code = 0;
            if (code == 0)
                executer_bloc(prog, i + 2, inst->autre ? inst->autre : inst->fin);
            else if (inst->autre)
                executer_bloc(prog, inst->autre + 1, inst->fin);
        } else if (inst->type == TANT_QUE) {
            int code = 0;
            while (executer_ligne(condition(inst)) == 0 && !termine && !interruption) {
                executer_bloc(prog, i + 2, inst->fin);
                code = dernier_code;
                if (termine || interruption)
                    return;
            }
            if (!termine && !interruption)
                dernier_code = code;
        } else {
            boucle_pour(prog, i);
        }
        i = inst->fin;
    }
}

static int terminer_programme(Programme *prog, int charge)
{
    if (charge == 0 && !interruption) {
        int fin = lier_blocs(prog, 0, 0);
        if (fin == prog->nombre) {
            executer_bloc(prog, 0, fin);
        } else {
            if (fin >= 0)
                erreur_script(prog, prog->instructions[fin].ligne, "mot-clé inattendu");
            dernier_code = 2;
        }
    } else {
        dernier_code = 2;
    }
    for (int i = 0; i < prog->nombre; i++)
        free(prog->instructions[i].texte);
    if (interruption)
        dernier_code = 130;
    return dernier_code;
}

int executer_suite(const char *ligne)
{
    Programme prog = {.source = "ocsh"};
    return terminer_programme(&prog, charger_ligne(&prog, ligne, 1));
}

int executer_script(const char *chemin, int facultatif)
{
    FILE *fichier = fopen(chemin, "r");
    if (!fichier) {
        if (facultatif && errno == ENOENT)
            return dernier_code;
        perror(chemin);
        return dernier_code = 1;
    }
    Programme prog = {.source = chemin};
    char *ligne = NULL;
    size_t taille = 0;
    int charge = 0;
    for (int numero = 1; !interruption && getline(&ligne, &taille, fichier) >= 0; numero++) {
        charge = charger_ligne(&prog, ligne, numero);
        if (charge < 0)
            break;
    }
    if (ferror(fichier) && !interruption) {
        perror(chemin);
        charge = -1;
    }
    free(ligne);
    fclose(fichier);
    return terminer_programme(&prog, charge);
}
