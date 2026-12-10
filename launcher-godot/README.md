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

### Editor visual de controles

Se añadió `screens/ControllerEditor.tscn`, accesible desde **Opciones → Controles → Abrir editor visual de controles**.

Incluye perfiles iniciales:
- DualShock 1
- DualShock 2
- DualShock 4

En el lienzo puedes arrastrar controles con ratón o pantalla táctil, añadir botones, cambiar su tamaño, eliminarlos y crear perfiles con nombre. El perfil se guarda en `user://dragonlr_controller_profiles.json` dentro del almacenamiento privado de la aplicación. El botón **COPIAR JSON** copia todos los perfiles al portapapeles para que puedas pegarlos en un archivo `.json` usando un editor de texto.

El catálogo contempla cruceta, sticks, botones de acción, L1/R1/L2/R2, L3/R3, Start, Select/Share, Options, botón PS y touchpad.

**Integración Android inicial:** durante la partida, abre el editor táctil nativo y pulsa **Importar**. Selecciona el archivo JSON creado desde Godot y elige el perfil. Se aplican las acciones compatibles con SDL y se guarda la distribución en las preferencias del juego. Para transferirlo desde Godot en Android: pulsa **COPIAR JSON**, pega el contenido en un editor de texto y guárdalo como archivo `.json`; después selecciónalo desde el juego. Los controles sin acción SDL equivalente (por ejemplo, touchpad) se omiten y se notifican como no compatibles.\n\n**Limitaciones:** esto configura el mando táctil en pantalla; no remapea botones físicos Bluetooth/USB. La transferencia es manual mediante archivo, no automática entre aplicaciones. La integración todavía no se ha probado en un dispositivo Android ni compilado en este entorno.
