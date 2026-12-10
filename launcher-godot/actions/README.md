# Biblioteca de acciones del launcher

Esta carpeta guarda comportamientos reutilizables para botones y otros controles.

## Organización prevista

- `navigation/`: abrir pantallas, volver y cambiar de sección.
- `settings/`: guardar y recuperar preferencias.
- `mods/`: activar, desactivar, importar y eliminar contenido.
- `system/`: abrir carpetas, consultar registros e iniciar el juego.
- `shared/`: acciones comunes y utilidades.

## Cómo reutilizar una acción

1. Busca la acción por categoría.
2. Revisa qué datos necesita y qué resultado produce.
3. Conecta el botón nuevo a esa acción desde su Inspector o desde su script.
4. Si necesitas un comportamiento distinto, crea una variante nueva sin modificar la acción original.
5. Prueba la acción en Play antes de usarla en el launcher completo.

## Reglas

- Mantener una acción por responsabilidad siempre que sea posible.
- Usar nombres claros y comentarios en español.
- No duplicar una acción que ya exista.
- Las acciones de interfaz no deben acceder directamente a APIs específicas de Android o PC; deben pasar por `LauncherKernel` o los servicios correspondientes.
- No guardar datos privados ni rutas personales dentro de esta carpeta.

## Estado

Esta biblioteca se está incorporando gradualmente. Los comportamientos actuales del launcher siguen en `scripts/launcher.gd`, `scripts/core/` y `scripts/services/`. Se moverán por partes para no romper las funciones existentes.
