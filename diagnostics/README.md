# DragonLR diagnostics

Coloca aquí los registros de diagnóstico completos (`.txt`) para su análisis y optimización.

- Conserva los archivos originales sin recortarlos ni editarlos.
- Usa nombres descriptivos con fecha y hora, por ejemplo `session_2026-12-12_153000.txt`.
- Sube los registros directamente a la rama `Optimization`.
- No incluyas datos personales, tokens ni credenciales.

## Captura para problemas del Graphics Synthesizer / PowerVR

Para que los contadores GS sean útiles, el registro debe incluir una sesión de combate real. Un registro limitado al Launcher, menú principal o selección de modo no ejercita los pases de renderizado de escenarios, personajes y efectos.

1. Inicia el juego con el backend que presenta el fallo (anota si es OpenGL o Vulkan y la escala interna).
2. Entra en un combate 1 contra 1 y espera a que se cargue completamente el escenario.
3. Reproduce el defecto visual y conserva el registro desde antes de entrar al combate hasta después de verlo.
4. Si el fallo depende de un efecto, incluye una repetición con ese efecto concreto (aura, explosión, rayo, desenfoque o transición).
5. No cambies varias opciones gráficas entre capturas. Para comparar dispositivos, conserva la misma ISO, versión, escenario, escala y secuencia de acciones.

## Contadores relevantes

- `gs-skip-sample reason=self-feedback`: una textura de framebuffer coincide con el destino del mismo dibujo. Es el caso de lectura/escritura simultánea que el GS todavía no reproduce.
- `gs-skip-sample reason=texture-mode`: se rechazó una lectura de framebuffer por un modo de textura no compatible; no debe confundirse con self-feedback.
- `srcFBP` y `dstFBP`: direcciones de los framebuffers de origen y destino, además de sus índices internos.
- `gs-skip`: totales por categoría en cada ventana de diagnóstico de 30 frames.
- `gl-diag` / `gl-tex-upload-summary`: fallos de blit, FBO y carga de texturas en OpenGL.
- `[media][texture] fallback=white reason=upload_failed`: el backend rechazó la carga; en OpenGL/PowerVR el diagnóstico captura el error GL y el caché ya no conserva esa textura incompleta.
- `[media][texture] fallback=white` con `backend_slots`, `cache_full`, `create_budget` o `cpu_alloc`: agotamiento de slots/caché, límite por frame o fallo de memoria de CPU.
- `gl-tex-upload`: etapa exacta (`before`, `bind-state` o `image-upload`) y código GL. Los errores `before` son previos a la carga y se registran aparte; no se atribuyen automáticamente a la nueva textura.
- `texture-budget`: creación aplazada por el límite de recursos del frame.

Los contadores en cero solo descartan esas rutas durante los frames registrados; no demuestran que funcionen correctamente si el defecto no se reprodujo. No se debe cambiar el comportamiento del renderizador basándose únicamente en una captura de menú.


### OpenGL / PowerVR replacement-texture uploads

PowerVR enables the GL texture-upload diagnostics automatically (or use `BT3_GL_TEX_UPLOAD_DIAG=1` on another renderer). The main GS texture cache and texture-pack mip uploads both report GL errors at the upload boundary. If any mip of a replacement pack fails, the partial GPU texture is destroyed and is not installed in the texture cache. A replacement already being applied to an existing cached texture leaves that prior texture untouched; during the first construction of a texture, the draw uses the renderer's white fallback for that frame. The next request can retry the replacement. Look for `pack fallback=original reason=upload_failed` alongside `gl-tex-upload` stage records and the periodic `gl-tex-upload-summary` counters. This is diagnostic-mode behavior; validate it on the target PowerVR device before changing texture budgets.
