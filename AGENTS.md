# LMMS-IA

Parche sobre LMMS 1.2.2. Qué hace y cómo se compila: `README.md`. Qué cambia en LMMS: `docs/cambios.md`; se actualiza con el parche. Formato de los proyectos: `docs/formato.md`.

- Documentación en español; código, comentarios, mensajes y commits (Conventional Commits) en inglés.
- El código nuevo va en `src/`. `patches/zz-lmms-ia.patch` solo lo conecta con LMMS: cuanto más pequeño, mejor.
- **Nunca perder trabajo de la persona:** ante la duda gana lo que tiene abierto, y lo descartado se guarda aparte.
- Todo lo que el formato no entienda se conserva como lo escribió LMMS. Un cambio de formato sube `FormatVersion`.
- Antes de commitear: `./build.sh --test`. Las pruebas usan copias y no abren ventanas.
- No tocar el LMMS oficial ni `~/.lmmsrc.xml`.
- Sin atribución de IA en commits.
