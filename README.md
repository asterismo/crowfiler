<p align="center"><img src="data/icons/hicolor/128x128/apps/crowfiler.png" alt="CrowFiler" width="128"></p>

# CrowFiler

*El cuervo se acuerda de dónde guardó cada cosa.* — *Lightweight GTK2 file
manager in C, between ROX-Filer and PCManFM: tabs, adjustable thumbnails,
USB devices.*

Administrador de archivos liviano, escrito en C con GTK+ 2, a medio camino
entre ROX-Filer y PCManFM. Tiene pestañas, tres vistas y abre cada archivo
con el programa que el sistema tiene para ese tipo, sin opciones de más.

<p align="center"><img src="data/screenshots/iconos.png" alt="CrowFiler, vista de íconos" width="640"></p>

## La familia

Seis programas chicos y rápidos en C con GTK+ 2, con el mismo aspecto, el
mismo instalador y las mismas traducciones. Andan bien en máquinas viejas y
en Slackware 15.0 de 32 bits. Los logos son del mismo juego, en estilo
GNUstep / WindowMaker: cada animal, de perfil, con su objeto.

| | Programa | Para qué |
|---|---|---|
| <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/48x48/apps/lynxview.png" width="32" alt=""> | [**LynxView**](https://github.com/asterismo/lynxview) | visor de imágenes al estilo IrfanView |
| <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-48.png" width="32" alt=""> | [**RhinoChat**](https://github.com/asterismo/rhinochat) | mensajería XMPP (Jabber) al estilo Pidgin |
| <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/48x48/apps/pelicanmail.png" width="32" alt=""> | [**PelicanMail**](https://github.com/asterismo/pelicanmail) | correo al estilo Sylpheed, con OpenPGP |
| <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/48x48/apps/otternews.png" width="32" alt=""> | [**OtterNews**](https://github.com/asterismo/otternews) | grupos de noticias (Usenet/NNTP) leídos como un foro |
| <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/48x48/apps/crowfiler.png" width="32" alt=""> | [**CrowFiler**](https://github.com/asterismo/crowfiler) | archivos, a medio camino entre ROX-Filer y PCManFM |
| <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/48x48/apps/owledit.png" width="32" alt=""> | [**OwlEdit**](https://github.com/asterismo/owledit) | editor de texto al estilo Geany, con edición en varias columnas |

Todos se compilan con `make`, se instalan con `make install` y traen
SlackBuild; los que ya tienen `./install.sh` y `./uninstall.sh` los usan
igual.

## Estado

**Versión 0.5.0: etapa 5 de 6.** Ya se usa para el trabajo de todos los
días: navegar, ver miniaturas, abrir, copiar, mover, renombrar, borrar,
marcadores y pendrives. Faltan los extras: terminal, comprimir y buscar
(ver *Plan*).

## Qué hace (versión 0.5.0)

- **Pestañas**, cada una con su propia carpeta y su propio historial
  (atrás/adelante).
  - *Ctrl+T* abre una pestaña nueva en la misma carpeta y *Ctrl+W* la cierra.
  - El **clic del medio** sobre una carpeta la abre en otra pestaña, y sobre
    una pestaña la cierra.
  - *Ctrl+Tab*, *Ctrl+RePág/AvPág* y *Alt+1…9* para cambiar de pestaña.
    Las pestañas se pueden reordenar arrastrándolas.
  - Con una sola pestaña, la fila de pestañas no se muestra.
- **Tres vistas**, que se cambian desde *Ver*:
  - **Íconos** (*Ctrl+1*). El tamaño va de 24 a 256 px con el
    deslizador de la barra de estado o con *Ctrl+*`+` y *Ctrl+*`-`
    (*Ctrl+0* vuelve al normal).
  - **Detallada** (*Ctrl+2*), con columnas de nombre, tamaño, tipo y fecha.
    Un clic en el encabezado ordena por esa columna y otro clic invierte el
    orden. El ancho de las columnas se recuerda.
  - **Compacta** (*Ctrl+3*): íconos chicos con el nombre al lado, en
    columnas.
- **Miniaturas** de fotos, imágenes y videos en la vista de íconos
  (*Ver → Miniaturas*, *Ctrl+M*), del tamaño de los íconos: se agrandan y
  achican con ellos, de 24 a 256 px.
  - Se hacen en un hilo aparte y **solo para lo que se ve** (y unos pocos
    de más, para cuando bajás): una carpeta con 1500 fotos abre enseguida y
    se generan solo las de la pantalla.
  - Se guardan en el **caché de freedesktop** (`~/.cache/thumbnails`, 128 y
    256 px), el mismo de Thunar, PCManFM, GIMP o LynxView, así que lo que
    ya miniaturizó otro programa sale al instante. Si un archivo cambia, su
    miniatura se rehace.
  - Las imágenes se leen ya achicadas y respetando la orientación de las
    fotos de celular. Para videos, PDF y otros tipos se usan los generadores
    instalados en `/usr/share/thumbnailers` (por ejemplo `ffmpegthumbnailer`
    para videos).
  - Las fotos llevan un marco fino y una sombra suave; los íconos y las
    imágenes con transparencia, no.
  - Archivos de más de 40 MB no se miniaturizan (se cambia con
    `thumbnail_max_mb` en la configuración).
  - En memoria se guardan como mucho 48 MB de miniaturas: con 1500 fotos
    abiertas el programa ocupa unos 40 MB.
- **Orden natural**: `foto2` va antes que `foto10`, sin distinguir
  mayúsculas, y las carpetas van primero (se puede desactivar).
- **Archivos ocultos** con *Ctrl+H*. La barra de estado dice cuántos hay.
- **Doble clic** (o *Enter*):
  - Una carpeta entra en ella.
  - Un archivo se abre con la aplicación asociada del sistema, la misma que
    usan Thunar y el escritorio (`~/.config/mimeapps.list`). Si no hay
    ninguna, se prueba con `xdg-open`.
  - Antes de ejecutar un programa, pregunta si querés *Ejecutarlo* o
    *Abrirlo* (en el editor).
- **Menú del clic derecho** (o la tecla *Menú* / *Mayús+F10*):
  - Sobre archivos: *Abrir*, *Abrir en una pestaña nueva* (carpetas),
    *Abrir con ▸* con las aplicaciones de ese tipo (la predeterminada
    primero) y *Abrir con otra aplicación…*, *Renombrar*, *Mandar a la
    papelera* y *Propiedades*. Si el clic cae sobre un archivo que no estaba
    elegido, queda elegido solo ese, como en Thunar.
  - Sobre el fondo: *Carpeta nueva*, *Seleccionar todo*, *Archivos ocultos*,
    *Ordenar por ▸*, *Actualizar* y las propiedades de la carpeta.
- **Abrir con otra aplicación** (*Ctrl+Mayús+O*): el diálogo de PelicanMail,
  con las aplicaciones recomendadas arriba, un campo para escribir un
  comando a mano (`gimp`, `xterm -e less`…) y *Usarla siempre* para dejarla
  como predeterminada en `~/.config/mimeapps.list`.
- **Renombrar** (*F2*): queda marcado el nombre sin la extensión, así se
  escribe el nombre nuevo sin tocar el `.jpg`. Avisa si ya hay algo con ese
  nombre.
- **Mandar a la papelera** (*Supr*): sin preguntar, porque se puede
  recuperar desde *Papelera*. Si el disco no tiene papelera (algunos
  pendrives o carpetas de red), lo dice.
- **Carpeta nueva** (*Ctrl+Mayús+N*), con un nombre libre ya propuesto.
- **Propiedades** (*Alt+Enter*), de lo elegido o, sin nada elegido, de la
  carpeta actual:
  - *General*: tipo, ubicación, tamaño exacto en bytes, fechas, destino si
    es un enlace y con qué se abre, con un botón *Cambiar…*.
  - El contenido de las carpetas (o de varios elementos juntos) se cuenta
    en segundo plano: el diálogo abre enseguida aunque haya miles de
    archivos.
  - *Permisos*: leer, escribir y ejecutar (o entrar, en las carpetas) para
    el dueño, el grupo y los otros; se aplican al marcarlos y se ven también
    en números (`644`).
- **Copiar, cortar y pegar** (*Ctrl+C*, *Ctrl+X*, *Ctrl+V*), con el mismo
  portapapeles que Thunar, PCManFM y Nautilus: se puede copiar en uno y
  pegar en otro. Pegar en la misma carpeta hace una copia
  («foto (copia).jpg»).
- **Arrastrar y soltar**, dentro de CrowFiler y desde y hacia otros
  programas. Soltar sobre una carpeta la usa de destino (se resalta).
  Sin teclas, en el mismo disco se mueve y entre discos se copia;
  con *Ctrl* se copia y con *Mayús* se mueve.
- **Borrar definitivamente** (*Mayús+Supr*), después de confirmar.
- **Todo en segundo plano**, cada tarea en su propio hilo:
  - Si dura más de medio segundo aparece una ventana como la de PCManFM:
    desde, hacia, archivo actual, porcentaje, cuánto va, velocidad y
    cuánto falta, con **Pausar/Seguir** y **Cancelar**.
  - Es una ventana común, con su decoración: se mueve y se minimiza, y en
    la barra de tareas el título muestra el porcentaje. Si hay que
    preguntar algo, se trae sola adelante. Cerrarla a mitad de camino
    pregunta si cancelar: la copia nunca se corta sin querer.
  - La tarea no depende de la pestaña: podés cambiar de carpeta, cerrar la
    pestaña o la ventana, y la copia termina igual. Si se cierra el
    programa, espera a que terminen las copias en curso.
  - Al terminar, lo pegado queda seleccionado en las pestañas que muestran
    el destino. Si fue una tarea larga y ninguna lo muestra, se abre una
    pestaña nueva con el destino (sin cambiar a ella).
- **Cuando el nombre ya existe**, pregunta mostrando los dos archivos
  (miniatura, tamaño, fecha y cuál es más reciente):
  - *Saltar* (mantener el que está), *Sobrescribir* o *Renombrar el nuevo*,
    con un nombre libre ya propuesto que se puede cambiar.
  - Con las carpetas, *Combinar*: lo nuevo va adentro y por cada archivo
    repetido se pregunta.
  - *Aplicar a todos los archivos* para no contestar lo mismo cien veces.
- **Integridad**:
  - Cada archivo se copia por tandas y se verifica por tamaño al terminar.
  - Si algo falla o se cancela, no queda un archivo a medias.
  - Al mover entre discos, cada original se borra recién cuando su copia
    está entera; lo que se saltó o falló queda donde estaba.
  - Mover en el mismo disco es un renombre: instantáneo.
  - Una carpeta no se puede copiar ni mover adentro de sí misma.
- **Barra de ubicación**: se puede escribir una ruta, `~/algo`, una ruta
  relativa o una URI (`trash:///`, `sftp://…`). Si es la ruta de un
  archivo, se abre su carpeta con el archivo marcado. Se llega con *Ctrl+L*.
- **Navegación**:
  - *Alt+←* / *Alt+→* y los botones laterales del mouse para atrás y
    adelante.
  - *Alt+↑* o *Retroceso* para subir; al subir queda marcada la carpeta de
    la que venías.
  - *Alt+Inicio* para ir a la carpeta personal y *F5* para actualizar.
- **Panel lateral** (*F9*; *Ctrl+F6* pone el foco ahí):
  - **Lugares**: carpeta personal, Escritorio, Documentos, Descargas,
    Imágenes, Música, Videos, sistema de archivos y papelera. Salen de
    `~/.config/user-dirs.dirs`; si ese archivo no existe, se muestran las
    que haya con los nombres de siempre (`Escritorio` o `Desktop`, etc.).
  - **Dispositivos**: pendrives, discos y carpetas de red, con GIO (gvfs +
    udisks2), sin ser root. Un clic en uno sin montar lo monta y lo abre;
    el botón ⏏ de la derecha (o *Ctrl+E*) lo expulsa.
    - Antes de expulsar se fija que no haya **copias desde o hacia ese
      dispositivo**: si las hay, avisa y no lo expulsa, para no dejar
      archivos incompletos.
    - Las pestañas que estaban adentro vuelven a la carpeta personal, así
      el sistema no dice que está «ocupado».
    - Cuando se puede sacar, lo avisa en la barra de estado («Ya se puede
      desconectar…»), sin ventanas que cerrar.
    - Si lo sacan sin expulsar, las pestañas que estaban adentro vuelven a
      la carpeta personal en vez de quedar en una carpeta que ya no existe.
  - **Marcadores**: los de GTK (`~/.gtk-bookmarks` y
    `~/.config/gtk-3.0/bookmarks`; se escriben los dos), los mismos de
    Thunar, PCManFM y los diálogos de abrir y guardar. Si otro programa los
    cambia, se actualizan solos.
    - *Ctrl+D* agrega la carpeta actual.
    - Clic derecho: abrir, abrir en una pestaña nueva, *Renombrar* (*F2*),
      *Subir* y *Bajar* (*Alt+↑/↓*) y *Quitar* (*Supr*).
    - Arrastrar una carpeta a la zona de marcadores la agrega.
  - Soltar archivos sobre un lugar, un pendrive o un marcador los copia ahí
    (con *Mayús*, los mueve); sobre la papelera, van a la papelera.
  - Un clic va a ese lugar (y el foco pasa a los archivos); el clic del
    medio lo abre en otra pestaña.
  - Con el foco en el panel, *Supr* y *F2* son del panel: nunca mandan
    archivos a la papelera.
- **Carpetas grandes sin trabarse**: el listado es asíncrono y por tandas,
  así que los archivos van apareciendo. Si algo cambia en la carpeta
  (otro programa crea, borra o modifica archivos), se actualiza sola.
- **Barra de estado**: cantidad de elementos y de ocultos, cuántos
  seleccionados y cuánto pesan, y el espacio libre del disco.
- **Archivos de más de 2 GB** también en 32 bits (`-D_FILE_OFFSET_BITS=64`).
- Recuerda la vista, el tamaño de los íconos, las miniaturas, el orden, los ocultos, el
  panel y el tamaño de la ventana en `~/.config/crowfiler/crowfiler.conf`.

<p align="center"><img src="data/screenshots/miniaturas.png" alt="Miniaturas a 128 px" width="640"></p>

<p align="center"><img src="data/screenshots/menu.png" alt="Menú del clic derecho" width="520"></p>

<p align="center"><img src="data/screenshots/progreso.png" alt="Copia en pausa" width="520"></p>

<p align="center"><img src="data/screenshots/panel.png" alt="Panel lateral con un pendrive" width="520"></p>

| Detallada | Compacta | Pestañas |
|---|---|---|
| <img src="data/screenshots/detallada.png" width="260" alt="Vista detallada"> | <img src="data/screenshots/compacta.png" width="260" alt="Vista compacta"> | <img src="data/screenshots/pestanas.png" width="260" alt="Dos pestañas"> |

## Dependencias

**Slackware 15.0** (32 o 64 bits)

| Paquete | Serie | Para qué |
|---|---|---|
| `gtk+2`, `glib2` | l | interfaz, GIO (listado, monitor de cambios) |
| `gvfs`, `udisks2`, `polkit` | (instalación completa) | papelera y pendrives: montar y expulsar sin ser root |
| `shared-mime-info` | l | reconocer los tipos de archivo |
| `xdg-utils` | x | respaldo para abrir archivos (`xdg-open`) |
| `ffmpegthumbnailer` | SlackBuilds.org | miniaturas de videos (opcional) |
| `gcc`, `make`, `pkg-config` | d | compilar |
| `gettext-tools` | d | traducciones (opcional) |

Todo viene en la instalación completa de Slackware 15.0 (GTK+ 2.24.33,
GLib 2.70). CrowFiler no usa nada de GLib más nuevo que la 2.70:
`make check-glib` lo comprueba.

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config gettext libgtk2.0-dev gvfs
sudo apt install ffmpegthumbnailer        # opcional: miniaturas de videos
```

## Instalar

La forma fácil, desde la carpeta del código:

```sh
./install.sh                  # compila e instala en /usr/local
./install.sh --deps           # además instala lo que falte (Debian/Ubuntu)
./install.sh --prefix /usr    # en otro lugar
```

`install.sh` detecta el sistema y revisa las dependencias. Si falta algo,
dice qué instalar; con `--deps` lo instala solo con `apt` en
Debian/Ubuntu. En Slackware no hace falta, porque ya viene todo. Pide la
contraseña de root (con `sudo` o `su`) solo para el paso de instalar.

Queda en el menú, en *Sistema*, con su ícono en todos los tamaños.

**A mano, con make**

```sh
make
sudo make install             # PREFIX=/usr/local por defecto
```

**Paquete de Slackware (SlackBuild)**

```sh
./install.sh --package
```

Eso usa `slackbuild/build-all.sh`, que arma el `.tgz` de CrowFiler con
`slackbuild/crowfiler.SlackBuild` y lo instala con `upgradepkg`. Los
paquetes quedan en `/tmp`. El SlackBuild detecta solo si la máquina es
i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org, con `crowfiler-0.5.0.tar.gz` en `slackbuild/`.

## Desinstalar

```sh
./uninstall.sh                # quita lo que instaló install.sh o el paquete
./uninstall.sh --purge        # además borra tu configuración (pregunta antes)
```

Si se instaló como paquete de Slackware, `uninstall.sh` usa `removepkg`
(también se puede correr `removepkg crowfiler` directamente). Si se instaló
a mano: `sudo make uninstall`, con el mismo `PREFIX`.

`--purge` borra `~/.config/crowfiler`. Tus archivos, tus marcadores de GTK y
las miniaturas compartidas de `~/.cache/thumbnails` no se tocan.

## Idiomas

| Idioma | Código |
|---|---|
| Español (rioplatense) | `es` |
| English (idioma base del código) | `en` |

CrowFiler usa el idioma del sistema (`LANG`). Para probar otro sin cambiar
nada:

```sh
LANGUAGE=en crowfiler
```

Las traducciones están en `po/` y se compilan con `msgfmt` (paquete
`gettext-tools` en Slackware, `gettext` en Debian/Ubuntu). Sin él, el
programa se compila igual, pero solo en inglés. Para agregar un idioma:

```sh
msginit -i po/crowfiler.pot -o po/pt.po -l pt_BR.UTF-8   # crear y traducir
echo pt >> po/LINGUAS
make
```

Después de cambiar textos en el código, `make pot` actualiza la plantilla
y los `.po`.

## Atajos de teclado

| Tecla | Función | Tecla | Función |
|---|---|---|---|
| `Enter`, doble clic | Abrir | `Ctrl+Enter` | Abrir en una pestaña nueva |
| `Ctrl+Mayús+O` | Abrir con otra aplicación | `Alt+Enter` | Propiedades |
| `Ctrl+C` / `Ctrl+X` | Copiar / cortar | `Ctrl+V` | Pegar |
| `F2` | Renombrar | `Supr` | Mandar a la papelera |
| `Mayús+Supr` | Borrar definitivamente | `Ctrl` / `Mayús` al soltar | Copiar / mover |
| `Ctrl+Mayús+N` | Carpeta nueva | `Ctrl+A` | Seleccionar todo |
| `Ctrl+T` / `Ctrl+W` | Abrir / cerrar pestaña | `Ctrl+N` | Ventana nueva |
| `Ctrl+Tab`, `Ctrl+AvPág` | Pestaña siguiente | `Alt+1…9` | Ir a la pestaña |
| `Alt+←` / `Alt+→` | Atrás / adelante | `Alt+↑`, `Retroceso` | Subir |
| `Alt+Inicio` | Carpeta personal | `Ctrl+L` | Escribir la ubicación |
| `Ctrl+1` / `2` / `3` | Íconos / detallada / compacta | `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Tamaño de los íconos |
| `Ctrl+M` | Miniaturas | `Ctrl+H` | Archivos ocultos |
| `F9` | Panel lateral | `F5` | Actualizar |
| `Ctrl+D` | Agregar a marcadores | `Ctrl+F6` | Ir al panel lateral |
| `Ctrl+E` (en el panel) | Expulsar el dispositivo | `Alt+↑` / `Alt+↓` (en el panel) | Subir / bajar el marcador |
| `Menú`, `Mayús+F10` | Menú del clic derecho | | |
| `Ctrl+Mayús+W` | Cerrar la ventana | `Ctrl+Q` | Salir |

## Uso

```
crowfiler                   # la carpeta personal
crowfiler ~/Fotos /tmp      # una pestaña por carpeta
crowfiler ~/notas.txt       # su carpeta, con el archivo marcado
```

## Plan

1. ~~Ventana, pestañas, vistas (íconos, detallada y compacta), orden,
   archivos ocultos, abrir con doble clic~~ ✔
2. ~~Miniaturas en un hilo aparte, solo para lo visible, con el caché
   freedesktop (`~/.cache/thumbnails`) y los generadores de
   `/usr/share/thumbnailers`; tamaño ajustable~~ ✔
3. ~~Menú del clic derecho, *Abrir con* (el diálogo de PelicanMail),
   renombrar, papelera, carpeta nueva y propiedades con permisos~~ ✔
   (copiar, cortar y pegar van con la etapa 4)
4. ~~Copiar, cortar, pegar, mover y borrar en segundo plano, con progreso y
   pausa; preguntar si el nombre ya existe; arrastrar y soltar~~ ✔
5. ~~Panel lateral: carpetas predeterminadas, dispositivos USB (montar,
   desmontar y expulsar sin ser root, sin cortar copias en curso) y
   marcadores (agregar, renombrar, ordenar, quitar, arrastrar)~~ ✔
6. Extras: abrir una terminal acá, comprimir y extraer, buscar en la carpeta

## Estructura

```
data/           logo (SVG y PNG de 16 a 256 px), lanzador .desktop y capturas
data/icons/make_icons.py  dibuja el logo, igual en toda la familia (make icons)
po/             traducciones (plantilla .pot y un .po por idioma)
slackbuild/     SlackBuild y build-all.sh para el paquete .tgz
install.sh      instalador; uninstall.sh lo deshace
src/main.c      arranque, argumentos
src/window.c    ventana: menú, barra, ubicación, pestañas, barra de estado
src/tab.c       una pestaña: listado asíncrono, monitor, las tres vistas,
                historial, selección, abrir
src/places.c    panel lateral: lugares, dispositivos (montar, expulsar) y
                marcadores
src/thumbs.c    miniaturas: hilo trabajador, caché freedesktop, generadores
src/openwith.c  Abrir con: submenú de aplicaciones y diálogo para elegir otra
src/ops.c       renombrar, papelera, carpeta nueva
src/jobs.c      copiar, mover y borrar en hilos, ventana de progreso, conflictos
src/clip.c      portapapeles (formato de GNOME/Thunar) y arrastrar y soltar
src/props.c     propiedades: general (tamaño en segundo plano) y permisos
src/util.c      íconos (con caché), formatos, rutas, abrir con la app asociada
src/prefs.c     preferencias (~/.config/crowfiler/crowfiler.conf)
```

## Ícono

El logo está dibujado en `data/icons/make_icons.py`, el mismo archivo en los
seis programas de la familia, así todos siguen siendo del mismo juego
(estilo GNUstep / WindowMaker: luz arriba a la izquierda, sombra suave,
contorno fino y el animal de perfil con su objeto). Para retocarlo se edita
ahí y se corre `make icons`, que escribe el SVG y los PNG de 16 a 256 px.
Necesita `rsvg-convert` (librsvg, serie l de Slackware; `librsvg2-bin` en
Debian/Ubuntu). `python3 data/icons/make_icons.py --hoja logos.png` dibuja
los seis juntos.

## Licencia

Código: GNU GPL v3 o posterior (ver `COPYING`). Copyright © 2026 Santiago Roland Alvarez (@asterismo).
Ícono: CC BY-SA 4.0.
