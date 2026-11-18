#define _POSIX_C_SOURCE 200809L

#include "ocsh.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int debut_nom(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int suite_nom(char c)
{
    return debut_nom(c) || (c >= '0' && c <= '9');
}

int nom_valide(const char *nom, size_t taille)
{
    if (!taille || !debut_nom(nom[0]))
        return 0;
    for (size_t i = 1; i < taille; i++) {
        if (!suite_nom(nom[i]))
            return 0;
    }
    return 1;
}

static int operateur(const char *p)
{
    if (*p == '<')
        return ENTREE;
    if (*p == '>')
        return p[1] == '>' ? AJOUT : SORTIE;
    if (*p == '-' && p[1] == '>')
        return PIPE;
    if (*p == '&')
        return FOND;
    return MOT;
}

static const char *saut_citation(const char *p, char fermeture, int niveau)
{
    if (niveau > 16)
        return NULL;
    while (*p && *p != fermeture) {
        if (fermeture == '\'') {
            p++;
        } else if (*p == '\\' && p[1]) {
            p += 2;
        } else if (fermeture != '\x60' && *p == '$' && p[1] == '(') {
            p = saut_citation(p + 2, ')', niveau + 1);
        } else if (fermeture != '\x60' &&
                   (*p == '\x60' || (fermeture == ')' && (*p == '\'' || *p == '"')))) {
            p = saut_citation(p + 1, *p, niveau + 1);
        } else {
            p++;
        }
        if (!p)
            return NULL;
    }
    return *p ? p + 1 : NULL;
}

const char *fin_instruction(const char *ligne)
{
    const char *p = ligne;
    int dans_mot = 0;

    while (*p && *p != ';' && (*p != '#' || dans_mot)) {
        if (*p == '\\' && p[1]) {
            p += 2;
            dans_mot = 1;
        } else if (*p == '\'' || *p == '"' || *p == '\x60' ||
                   (*p == '$' && p[1] == '(')) {
            if (*p == '$')
                p = saut_citation(p + 2, ')', 0);
            else
                p = saut_citation(p + 1, *p, 0);
            if (!p)
                return NULL;
            dans_mot = 1;
        } else {
            int type = operateur(p);
            dans_mot = !isspace((unsigned char)*p) && type == MOT;
            p += type == AJOUT || type == PIPE ? 2 : 1;
        }
    }
    return p;
}

static const char *lire_substitution(const char *p, char valeur[])
{
    int avec_dollar = *p == '$';
    const char *debut = p + (avec_dollar ? 2 : 1);
    const char *fin = saut_citation(debut, avec_dollar ? ')' : '\x60', 0);
    if (!fin) {
        fputs("ocsh : substitution non fermée ou trop imbriquée\n", stderr);
        return NULL;
    }
    char *ligne = strndup(debut, (size_t)(fin - 1 - debut));
    if (!ligne) {
        perror("strndup");
        return NULL;
    }
    if (!avec_dollar) {
        char *dst = ligne;
        for (char *src = ligne; *src; src++) {
            if (*src == '\\' && src[1] == '\x60')
                src++;
            *dst++ = *src;
        }
        *dst = '\0';
    }
    int code = substituer(ligne, valeur);
    free(ligne);
    return code == 0 ? fin : NULL;
}

static const char *lire_variable(const char *p, char valeur[], const char **texte)
{
    const char *debut = p + 1;
    const char *fin = debut;
    int accolades = *debut == '{';

    if (*debut == '?') {
        snprintf(valeur, MAX_MOT, "%d", dernier_code);
        *texte = valeur;
        return debut + 1;
    }
    if (*debut == '!') {
        valeur[0] = '\0';
        if (dernier_fond)
            snprintf(valeur, MAX_MOT, "%ld", dernier_fond);
        *texte = valeur;
        return debut + 1;
    }
    if (accolades) {
        debut++;
        fin = strchr(debut, '}');
        if (!fin || !nom_valide(debut, (size_t)(fin - debut))) {
            fputs("ocsh : variable incorrecte entre accolades\n", stderr);
            return NULL;
        }
    } else if (debut_nom(*debut)) {
        while (suite_nom(*fin))
            fin++;
    } else {
        *texte = "$";
        return p + 1;
    }
    size_t n = (size_t)(fin - debut);
    if (n >= MAX_MOT) {
        fputs("ocsh : nom de variable trop long\n", stderr);
        return NULL;
    }
    memcpy(valeur, debut, n);
    valeur[n] = '\0';
    *texte = getenv(valeur);
    if (!*texte)
        *texte = "";
    return fin + accolades;
}

static const char *lire_mot(const char *p, char mot[])
{
    size_t n = 0;
    char guillemet = '\0';

    while (*p) {
        if (!guillemet && (isspace((unsigned char)*p) || operateur(p) != MOT))
            break;
        if (*p == guillemet) {
            guillemet = '\0';
            p++;
            continue;
        }
        if (!guillemet && (*p == '\'' || *p == '"')) {
            guillemet = *p++;
            continue;
        }
        char valeur[MAX_MOT];
        char caractere[2] = {0, 0};
        const char *texte = caractere;
        if (*p == '\\' && guillemet != '\'' && p[1] &&
            (!guillemet || strchr("\\\"$\x60", p[1]))) {
            caractere[0] = p[1];
            p += 2;
        } else if (guillemet != '\'' && (*p == '\x60' || (*p == '$' && p[1] == '('))) {
            p = lire_substitution(p, valeur);
            if (!p)
                return NULL;
            texte = valeur;
        } else if (*p == '$' && guillemet != '\'') {
            p = lire_variable(p, valeur, &texte);
            if (!p)
                return NULL;
        } else {
            caractere[0] = *p++;
        }
        size_t taille = strlen(texte);
        if (taille >= MAX_MOT - n) {
            fputs("ocsh : argument trop long\n", stderr);
            return NULL;
        }
        memcpy(mot + n, texte, taille);
        n += taille;
    }
    if (guillemet) {
        fputs("ocsh : guillemet non fermé\n", stderr);
        return NULL;
    }
    mot[n] = '\0';
    return p;
}

int lire_jetons(const char *ligne, Jeton jetons[])
{
    int n = 0;
    const char *p = ligne;
    char mot[MAX_MOT];

    while (*p) {
        if (isspace((unsigned char)*p)) {
            p++;
            continue;
        }
        if (*p == '#')
            break;
        if (n == MAX_JETONS - 1) {
            fputs("ocsh : trop de mots ou d'opérateurs\n", stderr);
            goto erreur;
        }
        int type = operateur(p);
        if (type == MOT) {
            p = lire_mot(p, mot);
            if (!p)
                goto erreur;
            jetons[n].texte = strdup(mot);
            if (!jetons[n].texte) {
                perror("strdup");
                goto erreur;
            }
        } else {
            p += type == AJOUT || type == PIPE ? 2 : 1;
        }
        jetons[n++].type = type;
    }
    jetons[n].type = FIN;
    return 0;

erreur:
    jetons[n].type = FIN;
    liberer_jetons(jetons);
    return -1;
}

void liberer_jetons(Jeton jetons[])
{
    for (int i = 0; jetons[i].type != FIN; i++) {
        if (jetons[i].type == MOT)
            free(jetons[i].texte);
    }
}
