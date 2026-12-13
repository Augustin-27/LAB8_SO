# Podul cu greutate limitată

**W = 4, K = 3, P = 1.** Sincronizare numai cu semafoare: POSIX (`sem_t`) pe Linux, `CreateSemaphore` pe Windows.

| Folder | Fișiere | Ce conțin |
|---|---|---|
| `linux/` | `pod_v1.c`, `exec1_sens_opus.log`, `exec2_depasire_grea.log` | prima versiune (fără protecție la înfometare) și cele două execuții cerute |
| `linux/` | `pod_linux.c`, `pod_linux`, `pod_linux.log` | versiunea finală pentru Linux: `gcc -O2 -Wall -pthread -o pod_linux pod_linux.c` |
| `windows/` | `pod_windows.c`, `pod_windows.exe`, `pod_windows.log` | versiunea finală pentru Windows: `gcc -O2 -Wall -o pod_windows.exe pod_windows.c -lwinmm` |

Rulare, din folderul versiunii: `./pod_linux [nr_masini] [fisier_log]` sau `pod_windows.exe [nr_masini] [fisier_log]` (implicit 60 de mașini).

## Ideea

Un semafor binar (`mutex`) protejează starea podului și două cozi FIFO de mașini în așteptare, una pe sens. Fiecare mașină are un semafor privat, inițial 0, pe care doarme. Toate deciziile se iau în `schedule()`, apelată cu mutex-ul luat la fiecare cerere (`REQ`) și la fiecare ieșire (`EXIT`). Funcția scrie `ENTER` și face `V` pe semaforul mașinii admise. Fiecare mașină din coadă are două contoare, actualizate la fiecare `ENTER`:

- `opp_entered` numără mașinile din sens opus intrate de când a cerut accesul;
- `same_overtaken` numără mașinile din același sens, venite după ea, intrate înaintea ei.

## Regula f) – cel mult K = 3 mașini din sens opus

Cât timp sunt mașini pe pod, `schedule()` mai lasă să intre mașini pe sensul curent numai dacă nicio mașină din coada opusă nu are deja `opp_entered >= K`. Dacă una a ajuns la K, admiterea se oprește, podul se golește, iar la golire se alege sensul care are o mașină ajunsă la limită. Astfel o mașină poate vedea intrând cel mult K mașini din sens opus.

Limitare: dacă ambele cozi au mai mult de K mașini în același timp, nicio ordine nu poate respecta f) pentru toate mașinile. De aceea sosirile sunt împrăștiate pe `nr_masini × 50 ms` (`ARRIVAL_MS_PER_CAR`). Altfel podul ar fi suprasaturat și cozile ar crește necontrolat.

## Regula g) – cel mult P = 1 mașină venită după ea

Coada se parcurge în ordinea cererilor. Dacă o mașină nu încape, cele din spatele ei o pot depăși numai cât timp ea are `same_overtaken < P`. După o depășire, parcurgerea se oprește la ea: nimeni din spatele ei nu mai intră până nu intră ea. O mașină grea poate fi depășită cel mult o dată.

## De ce f) și g) nu contrazic regula e)

Regula e) cere ca o mașină să intre dacă pe pod nu sunt mașini din sens opus, greutatea ei încape și **nu așteaptă nicio mașină din sens opus**.

- **f)** oprește o mașină doar când o mașină din sens opus a atins limita K. Mașina oprită așteaptă deci o mașină din sens opus, exact cazul exceptat de e).
- **g)** oprește o mașină ușoară doar pentru a nu depăși a doua oară o mașină grea din față. Motivul există, deci mașina nu e ținută pe loc fără motiv. Așteptarea este și scurtă. Mașinile de pe pod ies după un timp finit (regula c), iar o mașină de cel mult 3 t încape oricând pe podul gol, pentru că W = 4. Mașina grea intră deci la prima golire a podului în care e rândul sensului ei, iar imediat după ea `schedule()` le admite pe cele din spate.
- Ambele reguli opresc admiterea numai cât timp pe pod sunt mașini. Când podul e gol și cineva așteaptă, `schedule()` lasă întotdeauna să intre cel puțin o mașină. Podul nu stă niciodată gol cât timp există mașini care așteaptă, iar orice mașină eligibilă e admisă chiar la evenimentul (`REQ` sau `EXIT`) care a făcut-o eligibilă.
