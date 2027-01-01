# RetroHubEmu

Frontend multi-sistema em C++17 baseado em **cores `libretro`** + biblioteca oficial **`rcheevos` (RetroAchievements)** + interface gráfica **SDL2 / OpenGL / Dear ImGui**.

## Sistemas configurados

| Sistema | Pasta de ROMs | Extensões | Cores `libretro` procurados (em `cores/`) | RetroAchievements |
| --- | --- | --- | --- | --- |
| **SNES** | `roms/snes/` | `.sfc`, `.smc`, `.swc`, `.fig`, `.bs`, `.zip` | `snes9x_libretro`, `bsnes_libretro` | Ativo (`RC_SYSTEM_SUPER_NINTENDO = 3`) |
| **GBA** | `roms/gba/` | `.gba`, `.agb`, `.bin`, `.zip` | `mgba_libretro`, `vba_next_libretro`, `gpsp_libretro` | Ativo (`RC_SYSTEM_GAMEBOY_ADVANCE = 5`) |
| **PS2** | `roms/ps2/` | `.iso`, `.chd`, `.cso`, `.bin`, `.mdf`, `.gz`, `.elf` | `lrps2_libretro`, `pcsx2_libretro`, `pcee2_libretro` | Ativo (`RC_SYSTEM_PLAYSTATION_2 = 21`) — requer BIOS em `system/pcsx2/bios/` ou `system/` |
| **3DS** | `roms/3ds/` | `.3ds`, `.cci`, `.cxi`, `.cia`, `.3dsx`, `.app` | `azahar_libretro`, `citra_libretro`, `lime3ds_libretro` | Estrutura pronta no `rcheevos` (`RC_SYSTEM_NINTENDO_3DS = 62`), mas sets oficiais ainda aguardam rollout do RetroAchievements |

## Como compilar

### Linux (Ubuntu / Debian)

```bash
sudo apt-get update
sudo apt-get install -y cmake g++ pkg-config libsdl2-dev libcurl4-openssl-dev libgl1-mesa-dev libglu1-mesa-dev

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### Executar

```bash
./build/RetroHubEmu
```

Opções de linha de comando:
- `--rom <caminho>`: carrega uma ROM diretamente ao iniciar
- `--config <arquivo.ini>`: usa um arquivo de configuração customizado
- `--self-test`: executa os testes automatizados internos

## Como instalar cores e jogos

1. Baixe os cores `libretro` compatíveis com seu sistema operacional (`.so` no Linux, `.dll` no Windows, `.dylib` no macOS) e coloque-os em `cores/`.
2. Coloque suas ROMs/ISOs nas respectivas subpastas de `roms/`: `roms/snes/`, `roms/gba/`, `roms/ps2/`, `roms/3ds/`.
3. Para **PlayStation 2**, coloque sua BIOS legalmente extraída (ex.: `scph39001.bin`) em `system/pcsx2/bios/` ou diretamente em `system/`.
4. Abra a aba **RetroAchievements**, faça login com sua conta (apenas o token de sessão é salvo em `config.ini`, nunca a senha).

## Atalhos e Controles

- **`F1`** ou **`Esc`**: abre/fecha o menu em jogo
- **`F2`**: reinicia o jogo
- **`F11`**: tela cheia
- **Teclado:** Setas/`WASD` = D-Pad, `Z` = B, `X` = A, `C` = X, `V` = Y, `Q` = L, `E` = R, `Enter` = Start, `Backspace`/`RShift` = Select
- **Controle (Gamepad):** mapeamento automático via `SDL_GameController`

## Estrutura do projeto

- `src/systems.{hpp,cpp}`: registro dos sistemas (`SNES`, `GBA`, `PS2`, `3DS`), extensões, descoberta de cores, scanner de ROMs e verificação de BIOS PS2.
- `src/config.{hpp,cpp}`: persistência de configurações em `config.ini`.
- `src/libretro_host.{hpp,cpp}`: carregamento dinâmico de cores `libretro`, vídeo/áudio/input, hook `RETRO_ENVIRONMENT_SET_HW_RENDER` (OpenGL) e leitura de memória para `rcheevos`.
- `src/ra_client.{hpp,cpp}`: integração oficial com `RetroAchievements/rcheevos` (`rc_client`), HTTP assíncrono via `libcurl` com despacho seguro na thread principal, Rich Presence, conquistas e notificações *toast*.
- `src/app.{hpp,cpp}`: interface gráfica SDL2 + OpenGL2 + Dear ImGui e loop principal de emulação.
- `src/main.cpp`: ponto de entrada e suite `--self-test`.
