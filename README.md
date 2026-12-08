# OCSH — Mini-shell en C

Made by Achraf Marouane, ELMECHRAFI Noamane, NEJMI Mouad, and DALLALI Meriem.

OCSH lit une commande, la lance puis affiche de nouveau le prompt `ocsh>`. Le projet utilise GCC et les fonctions POSIX vues en travaux pratiques, dont `fork()`, `execvp()`, `waitpid()`, `pipe()` et `dup2()`.

## Vidéo de présentation

[Voir la présentation et la démonstration d’OCSH](OCSH_presentation.mp4)

| Temps | Contenu |
|---|---|
| 0:00 | Introduction |
| 0:20 | Qu’est-ce qu’un shell ? |
| 0:50 | Organisation du projet |
| 1:15 | Partie 1 — Les signaux |
| 1:50 | Partie 2 — Les commandes intégrées |
| 2:25 | Partie 3 — Redirections et pipes |
| 3:10 | Partie 4 — Terminal et boucle principale |
| 3:45 | Démonstration |
| 4:35 | Conclusion |

## Compiler et lancer

Se placer dans le dossier du projet depuis un terminal Linux ou Ubuntu sous WSL. Sur Debian ou Ubuntu, le paquet `build-essential` fournit GCC et Make.

```bash
make
./ocsh
```

Pour exécuter un fichier de commandes, lancer `./ocsh exemple.ocsh`. Pour quitter le shell, taper `quit` ou utiliser Ctrl+D sur une ligne vide. La commande `make clean` retire l’exécutable compilé.

## Commandes

| Commande intégrée | Utilisation | Alias | Programme Linux |
|---|---|---|---|
| `go [dossier]` | Changer de dossier. Sans argument, aller dans `$HOME`. | `list` | `ls` |
| `quit [code]` | Quitter avec le dernier statut ou avec un code de 0 à 255. | `show` | `cat` |
| `path` | Afficher le dossier courant. | `copy` | `cp` |
| `say [-n] [texte...]` | Afficher le texte. L’option `-n` retire le saut de ligne. | `move` | `mv` |
| `info` | Afficher l’aide. | `del` | `rm` |
| `past` | Afficher l’historique numéroté de la session. | `newdir` | `mkdir` |
| `osinfo` | Afficher « Systèmes d’Exploitation –- UIR/ESIN ». | `newfile` | `touch` |
| `export NOM=valeur` | Définir une variable accessible aux processus fils. | | |

Les commandes externes se lancent par leur nom, recherché dans `PATH`, ou par leur chemin. Chaque étape d’un pipeline accepte une redirection d’entrée et une redirection de sortie.

```text
say hello > f.txt
say encore >> f.txt
wc -l < f.txt
show f.txt -> grep hello -> wc -l
sleep 10 &
say $!
false; say $?
```

`>` crée ou vide le fichier, `>>` ajoute à la fin et `<` lit l’entrée depuis un fichier. `->` relie la sortie d’une commande à l’entrée de la suivante. `&` en fin de pipeline rend le prompt immédiatement et `$!` donne le PID de la dernière étape lancée en arrière-plan. `$?` donne le statut de la dernière commande, ou celui de l’étape de droite pour un pipeline au premier plan. Ctrl+C interrompt une commande au premier plan ou efface la saisie en cours.

### Variables et substitutions

```text
export COURS="Systèmes d’Exploitation"
say "$COURS"
say "${COURS} à l’UIR"
say "$(path)"
say `path`
```

Les apostrophes gardent le texte littéral. Les guillemets doubles permettent les expansions. Une expansion reste dans le mot où elle apparaît, même si sa valeur contient des espaces. La substitution exécute la commande dans un fils, récupère sa sortie standard et retire les sauts de ligne finaux.

En mode interactif, OCSH exécute `$HOME/.ocshrc` avant le premier prompt si le fichier existe. On peut y mettre par exemple `export COURS=SE`. Les flèches Haut et Bas rappellent les commandes de la session, sur les 100 dernières lignes saisies. Tab complète les préfixes simples de commandes, de fichiers et de dossiers. Si plusieurs noms correspondent, Tab ajoute leur partie commune.
