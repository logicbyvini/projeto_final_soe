# Publicar a V4.2 no GitHub

## Antes do commit

1. Baixe e extraia `Visao_SOE_v4_2_GitHub.tar.gz`.
2. Copie o conteúdo de `Visao_SOE_v4_2/` para a raiz do clone do repositório
   `logicbyvini/projeto_final_soe`.
3. Não copie configurações locais, logs, bancos, modelos LBF, binários ou `.o`.
4. Revise `git status` antes de adicionar os arquivos.

## Publicação em branch de release (recomendado)

No PowerShell, dentro do clone do repositório:

```powershell
git switch main
git pull --ff-only origin main
git switch -c release/v4.2
git status
git add -A
git diff --cached --stat
git diff --cached
git commit -m "release: publish SOE v4.2"
git push -u origin release/v4.2
```

Depois abra um Pull Request de `release/v4.2` para `main` no GitHub e revise
os arquivos antes de mesclar.

Se a branch principal se chamar `master`, substitua `main` por `master`.

## Publicação direta na branch principal

Somente se você tiver certeza de que o conteúdo local está correto:

```powershell
git switch main
git pull --ff-only origin main
git add -A
git diff --cached --stat
git commit -m "release: publish SOE v4.2"
git push origin main
```

## Verificação pós-push

```powershell
git status
git log -1 --oneline
git remote -v
```

O `.gitignore` exclui logs JSONL, bancos SQLite, binários, objetos compilados,
configurações locais e o modelo LBF. Mesmo assim, revise `git status` e
`git diff --cached` antes do push.

Não adicione senha Azure, chave SSH privada, token Tailscale, `/etc/soe/soe.env`,
`/etc/default/dms-monitor` nem `models/lbfmodel.yaml`.
