# DragonLR Launcher - Godot Edition

Proyecto independiente de launcher para Godot 4.

- Rama: launcher-godot
- Carpeta: launcher-godot/
- Escena principal: Main.tscn
- Script de navegación: scripts/launcher.gd

## Abrir en Godot

1. Descarga o clona la rama launcher-godot.
2. En Godot 4, elige Importar.
3. Selecciona la carpeta launcher-godot, donde está project.godot.
4. Abre Main.tscn para editar visualmente la distribución.
5. Pulsa F6 para ejecutar la escena o F5 para ejecutar el proyecto.

## Estado de esta primera etapa

Ya existe una base navegable para rediseñar la interfaz:

- Inicio y selección de juego.
- Menú principal de Budokai Tenkaichi 3.
- Empezar, Biblioteca y Misc.
- Categorías de Mods.
- Categorías de Opciones con controles de vista previa.
- Avanzado, Info, Debug e Historial.
- Navegación entre pantallas y paneles.

## Lo que todavía no está portado

Esta primera entrega es la conversión de la estructura visual y navegación. No se simulan operaciones que todavía no existen. Quedan pendientes los puentes Android y la conversión de servicios:

- Selector de documentos Android e importación de ISO.
- Extracción nativa de ISO (nativeStartExtraction, nativePollExtraction).
- Persistencia de la biblioteca y carpetas privadas.
- Importación de archivos y carpetas de mods.
- Descarga y verificación de Dragon Environment.
- Lectura/escritura de bt3_settings.txt.
- Diagnósticos, logs y exportación/compartición de registros.
- Apertura de la actividad del juego SDL3 (se añadirá cuando el launcher independiente ya esté estable).

Los controles de Opciones son de demostración: guardan valores en memoria durante la ejecución, pero todavía no cambian la configuración real del juego.

## Decisión de arquitectura

Godot es la aplicación del launcher. El juego DragonLR no se convierte a Godot: se mantiene como aplicación/port separado. La comunicación para iniciar el juego y administrar archivos se añadirá posteriormente mediante un plugin Android de Godot y una integración Android específica.

La escena Main.tscn contiene la estructura visual principal para que puedas ajustar márgenes, tamaños, paneles y distribución desde el editor. Los botones y el contenido dinámico se generan desde scripts/launcher.gd.


## Dos interfaces editables: launcher y menú durante la partida

El proyecto tendrá dos superficies de diseño separadas:

1. **Launcher principal (Godot):** la aplicación independiente que se abre antes del juego. Su escena principal es `Main.tscn`.
2. **Menú dentro del juego (Godot como editor visual):** su plantilla editable está en `screens/InGameMenuDesign.tscn`. El menú real se mostrará dentro del juego cuando se pulse START + SELECT; Godot no se ejecutará dentro del proceso del juego.

### Cómo se conectarán

- Godot será el entorno para diseñar y ajustar la composición visual.
- El menú de partida se adaptará después al renderizador y al sistema de entrada nativos del port, conservando la activación START + SELECT.
- El puente compartirá una configuración visual (colores, tamaños, márgenes, textos, categorías y recursos) para evitar mantener dos diseños manuales.
- La escena `InGameMenuDesign.tscn` es por ahora una **plantilla de diseño y previsualización**, no está inyectada ni conectada al juego.

### Estado y siguientes etapas

- [x] Separar conceptualmente el launcher principal y el menú de partida.
- [x] Añadir una escena independiente editable para previsualizar el menú START + SELECT.
- [ ] Convertir los controles dinámicos del launcher en escenas reutilizables editables desde el Inspector.
- [ ] Definir un formato de configuración compartido y exportable desde Godot.
- [ ] Adaptar la configuración al menú nativo del port y conectar todas sus acciones.
- [ ] Probar la combinación START + SELECT durante partida, menús, pausa y pantallas compatibles.

**Importante:** la escena de previsualización no modifica todavía el juego ni reemplaza su menú nativo. La integración se hará en el código del port, manteniendo intacto el motor del juego.

## Componentes visuales reutilizables

La interfaz principal ya utiliza escenas independientes para los elementos que se repiten:

- `components/LauncherButton.tscn`: botones de navegación y acciones.
- `components/LauncherNote.tscn`: textos informativos.
- `components/LauncherToggle.tscn`: interruptores de opciones.
- `components/LauncherSliderRow.tscn`: fila de ajuste con etiqueta y deslizador.

Puedes abrir cualquiera de estas escenas desde el panel **FileSystem** de Godot y cambiar sus propiedades visuales. Los cambios de estilo se reflejarán en las instancias que crea el launcher.

El script `scripts/launcher.gd` conserva la navegación y los valores de demostración, pero ahora instancia estos componentes en lugar de construir desde cero esos cuatro tipos de controles.

**Estado:** el contenido de las pantallas principales ya está separado en escenas editables. Sigue pendiente conectar las acciones reales del launcher Android. Los valores de opciones siguen siendo temporales y no se guardan.

## Pantallas editables y editor de controles

Las vistas principales del launcher comparten el marco de navegación de `Main.tscn`, pero su contenido ahora está separado en escenas editables:

- `screens/HomeScreen.tscn`
- `screens/GameScreen.tscn`
- `screens/StartScreen.tscn`
- `screens/ModsScreen.tscn`
- `screens/OptionsScreen.tscn`
- `screens/AdvancedScreen.tscn`

Puedes abrir cada escena y modificar sus textos, tamaños, colores y estructura desde el editor de Godot. La navegación y las acciones siguen coordinadas por `scripts/launcher.gd`.

### Editor visual de controles y temas

Se añadió `screens/ControllerEditor.tscn`, accesible desde **Opciones → Controles → Abrir editor visual de controles**.

El editor permite organizar la posición y el tamaño de los controles y diseñar su apariencia desde Godot:
- Temas predeterminados: **DragonLR Style**, **DualShock clásico** y **Minimalista**.
- Colores de relleno, borde y estado pulsado.
- Transparencia y grosor del borde.
- Forma circular, cuadrada o redondeada.
- Vista previa inmediata de los cambios en el lienzo.
- Perfiles de distribución separados para DualShock 1, DualShock 2, DualShock 4 y perfiles personalizados.

Los perfiles se guardan en `user://dragonlr_controller_profiles.json`. **COPIAR TEMA** copia únicamente el diseño visual al portapapeles y **EXPORTAR TEMA** genera `user://dragonlr_controller_theme.json`.

### Aplicación del tema en Android

El renderizador táctil nativo lee `port/android/app/src/main/assets/controller_theme.json` al iniciar. Ese archivo contiene colores, transparencia, grosor del borde y forma de los controles. Se incluye **DragonLR Style** como tema predeterminado, con una paleta verde.

Para aplicar un diseño personalizado creado en Godot, exporta el tema y reemplaza el archivo de assets indicado antes de compilar el APK. El juego dibuja los botones con su propio renderizador Android; Godot no se ejecuta dentro del juego.

**Alcance y límites:** esta etapa cambia la presentación visual del conjunto de controles táctiles, no sus acciones ni la asignación de mandos físicos Bluetooth/USB. La distribución de posiciones del lienzo de Godot continúa siendo una vista de diseño y no se aplica automáticamente al juego. La compilación y prueba en un dispositivo Android siguen pendientes.
