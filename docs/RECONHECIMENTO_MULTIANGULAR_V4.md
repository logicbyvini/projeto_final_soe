# Reconhecimento facial multiangular — V4.2

## Estratégia facial

A detecção prioriza o cascade frontal. Quando necessário, utiliza um cascade
frontal alternativo e o cascade de perfil na imagem original e espelhada. A
histerese reduz a alternância de classificação entre frontal e perfil.

## Classificação ocular

A classificação LBF calcula EAR individual para cada olho (landmarks 36–41 e
42–47), calibra as referências separadamente e mantém estável o olho selecionado.
O olho escolhido deve permanecer geometricamente válido para que o EAR seja
interpretado.

## Limitação da pose

O modelo LBF clássico não foi treinado especificamente para câmera elevada a
45°. A detecção do rosto não garante que os landmarks das pálpebras estejam
corretos. A calibração ajusta limiares a partir dos valores medidos; ela não
corrige pontos posicionados incorretamente.

Se o EAR de olhos abertos e fechados não se separar na posição instalada, não
reduza os limiares indiscriminadamente. Reavalie a posição da câmera ou utilize
um modelo de landmarks treinado para poses oblíquas.
