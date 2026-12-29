<p align="center"><img src="data/icons/hicolor/128x128/apps/crowfiler-logo.png" alt="CrowFiler" width="128"></p>

# CrowFiler

*El cuervo se acuerda de dónde guardó cada cosa.* — *Lightweight GTK2 file
manager in C, between ROX-Filer and PCManFM: tabs, adjustable thumbnails,
USB devices.*

Administrador de archivos liviano, escrito en C con GTK+ 2, a medio camino
entre ROX-Filer y PCManFM. Tiene pestañas, tres vistas y abre cada archivo
con el programa que el sistema tiene para ese tipo, sin opciones de más.

<p align="center"><img src="data/screenshots/iconos.png" alt="CrowFiler, vista de íconos" width="640"></p>

## La familia

Ocho programas chicos y rápidos en C con GTK+ 2, con el mismo aspecto, el
mismo instalador y las mismas traducciones. Andan bien en máquinas viejas y
en Slackware 15.0 de 32 bits. Los logos son del mismo juego, en estilo
GNUstep / WindowMaker: cada animal, de perfil, con su objeto. En la barra
de tareas y en el dock, el ícono muestra lo que hace cada programa, con su
forma y su color para reconocerlo de un vistazo, y el animalito chico. La barra de herramientas
(RhinoChat no tiene, como Pidgin) se ve igual en todos: normal, con los íconos y el nombre abajo, o compacta,
solo con íconos chicos (*Ver → Barra de herramientas compacta*, *Ctrl+Alt+H*).

| Logo | Ícono | Programa | Para qué |
|---|---|---|---|
| <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/48x48/apps/lynxview-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/32x32/apps/lynxview.png" width="32" alt=""> | [**LynxView**](https://github.com/asterismo/lynxview) | visor de imágenes al estilo IrfanView |
| <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-logo-48.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-32.png" width="32" alt=""> | [**RhinoChat**](https://github.com/asterismo/rhinochat) | mensajería XMPP (Jabber) al estilo Pidgin |
| <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/48x48/apps/pelicanmail-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/32x32/apps/pelicanmail.png" width="32" alt=""> | [**PelicanMail**](https://github.com/asterismo/pelicanmail) | correo al estilo Sylpheed, con OpenPGP |
| <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/48x48/apps/otternews-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/32x32/apps/otternews.png" width="32" alt=""> | [**OtterNews**](https://github.com/asterismo/otternews) | grupos de noticias (Usenet/NNTP) leídos como un foro |
| <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/48x48/apps/crowfiler-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/32x32/apps/crowfiler.png" width="32" alt=""> | [**CrowFiler**](https://github.com/asterismo/crowfiler) | archivos, a medio camino entre ROX-Filer y PCManFM |
| <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/48x48/apps/owledit-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/32x32/apps/owledit.png" width="32" alt=""> | [**OwlEdit**](https://github.com/asterismo/owledit) | editor de texto al estilo Geany, con edición en varias columnas |
| <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/48x48/apps/dogreader-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/32x32/apps/dogreader.png" width="32" alt=""> | [**DogReader**](https://github.com/asterismo/dogreader) | lector de PDF liviano, para leer y corregir con comentarios |
| <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/48x48/apps/batradio-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/32x32/apps/batradio.png" width="32" alt=""> | [**BatRadio**](https://github.com/asterismo/batradio) | radio por internet, al estilo Goodvibes |

Todos se compilan con `make`, se instalan con `make install` y traen
SlackBuild; los que ya tienen `./install.sh` y `./uninstall.sh` los usan
igual.

## Estado

**Versión 0.6.0: las seis etapas del plan están hechas.** Navegar, ver
miniaturas, abrir, copiar, mover, renombrar, borrar, marcadores y
pendrives, y además una terminal abajo (*F4*), comprimir y extraer, filtrar
y buscar.

## Qué hace (versión 0.6.0)

- **Pestañas**, cada una con su propia carpeta y su propio historial
  (atrás/adelante).
  - *Ctrl+T* abre una pestaña nueva en la misma carpeta y *Ctrl+W* la cierra.
  - El **clic del medio** sobre una carpeta la abre en otra pestaña, y sobre
    una pestaña la cierra.
  - *Ctrl+Tab*, *Ctrl+RePág/AvPág* y *Alt+1…9* para cambiar de pestaña.
    Las pestañas se pueden reordenar arrastrándolas.
  - Con una sola pestaña, la fila de pestañas no se muestra.
- **Tres vistas**, que se cambian desde *Ver*:
  - **Íconos** (*Ctrl+1*), como en PCManFM: el nombre centrado debajo, en
    dos renglones como mucho y con «…» si no entra (el nombre completo
    sale al pasar el mouse), sin guiones agregados al partir palabras y
    con poco espacio entre filas. El tamaño va de 24 a 256 px con el
    deslizador de la barra de estado o con *Ctrl+*`+` y *Ctrl+*`-`
    (*Ctrl+0* vuelve al normal).
  - **Detallada** (*Ctrl+2*), con columnas de nombre, tamaño, tipo y fecha.
    Un clic en el encabezado ordena por esa columna y otro clic invierte el
    orden. El ancho de las columnas se recuerda.
  - **Compacta** (*Ctrl+3*): íconos chicos con el nombre al lado, en
    columnas que se leen de arriba abajo (la rueda del mouse las corre de
    costado).
  - En íconos y compacta se selecciona **arrastrando un rectángulo**, y
    **escribir el principio de un nombre** salta a ese archivo. El
    rectángulo se puede empezar también en el pasillo entre dos íconos;
    con *Ctrl* se suma a lo que ya estaba elegido (para elegir dos grupos
    en zonas distintas).
  - **Columnas justificadas**: al agrandar o achicar la ventana, el espacio
    que sobra se reparte entre las columnas, en vez de quedar un hueco a la
    derecha que crece hasta que entra otra columna.
  - **Espaciado** (*Ver → Espaciado*): *Compacto* (*Ctrl+Alt+1*), *Normal*
    (*Ctrl+Alt+2*, el de PCManFM) o *Amplio* (*Ctrl+Alt+3*). Cambia el ancho
    de las etiquetas, la separación entre filas y columnas, y el alto de las
    filas en la vista detallada.
- **Rápido con carpetas enormes**: una carpeta de 7600 archivos abre en
  menos de medio segundo y el scroll no se traba mientras llegan las
  miniaturas.
  - La lista se arma sin la vista conectada y se ordena una sola vez al
    terminar (agregarlos de a uno, ordenados y con la vista conectada,
    tardaba más de 12 segundos).
  - La vista de íconos es la de PCManFM (*ExoIconView*, de libfm), que
    guarda la medida de cada elemento: el GtkIconView de GTK2 vuelve a
    medir los 7600 nombres cada vez que cambia uno (por ejemplo, cuando
    llega una miniatura), y con eso el scroll se trababa.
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
- **Archivos ocultos** con *Ctrl+H*, con el botón *Ocultos* de la barra de
  herramientas, desde *Ver* o desde el clic derecho sobre el fondo. La barra
  de estado dice cuántos hay.
- **Doble clic** (o *Enter*):
  - Una carpeta entra en ella.
  - Un archivo se abre con la aplicación asociada del sistema, la misma que
    usan Thunar y el escritorio (`~/.config/mimeapps.list`). Si no hay
    ninguna, se prueba con `xdg-open`.
  - Antes de ejecutar un programa, pregunta si querés *Ejecutarlo* o
    *Abrirlo* (en el editor).
- **Abrir con un solo clic** (*Ver → Abrir con un solo clic*,
  *Ctrl+Alt+U*; viene apagado): un clic abre archivos y carpetas, como un
  enlace; con *Ctrl* o *Mayús* + clic solo se elige, y arrastrar sigue
  andando. Vale para todas las vistas y se guarda en `single_click`.
- **Menú del clic derecho** (o la tecla *Menú* / *Mayús+F10*):
  - Las opciones están en el **mismo orden que en PCManFM**, para pasar de
    uno al otro sin buscar.
  - Sobre archivos: *Abrir*, las aplicaciones de ese tipo a la vista, con
    su ícono (la predeterminada primero; si se eligieron tipos distintos,
    como un JPG, un PNG y un TIFF, las que sirven para todos, como el
    GIMP), *Abrir con otra aplicación…*;
    *Comprimir…* (y *Extraer* si son comprimidos); *Cortar*, *Copiar*,
    *Mandar a la papelera*, *Borrar definitivamente*, *Copiar ruta(s)*;
    *Renombrar…*; *Propiedades*.
  - Sobre carpetas: *Abrir*, *Abrir en una pestaña nueva*, *Abrir en una
    ventana nueva* (*Mayús+Enter*), *Abrir en una terminal*
    (*Ctrl+Mayús+T*); *Abrir con ▸*; *Agregar lo elegido a marcadores*
    (*Ctrl+Mayús+D*), *Comprimir…*; *Cortar*, *Copiar*, *Pegar adentro de
    la carpeta* (*Ctrl+Mayús+V*), *Mandar a la papelera*, *Borrar
    definitivamente*, *Copiar ruta(s)*; *Renombrar…*; *Propiedades*.
  - **Copiar ruta(s)** (*Ctrl+Alt+C*): la ruta completa de lo elegido, una
    por renglón, a los dos portapapeles (el de *Ctrl+V* y el del botón del
    medio). Sin nada elegido, la de la carpeta actual.
  - Si el clic cae sobre un archivo que no estaba elegido, queda elegido
    solo ese, como en Thunar.
  - Sobre el fondo: *Carpeta nueva*, *Seleccionar todo*, *Archivos ocultos*,
    *Ordenar por ▸*, *Actualizar* y las propiedades de la carpeta.
- **Abrir con otra aplicación** (*Ctrl+Mayús+O*): el diálogo de PelicanMail,
  con las aplicaciones recomendadas arriba, un campo para escribir un
  comando a mano (`gimp`, `xterm -e less`…) y *Usarla siempre* para dejarla
  como predeterminada en `~/.config/mimeapps.list`.
- **Renombrar** (*F2*): queda marcado el nombre sin la extensión, así se
  escribe el nombre nuevo sin tocar el `.jpg`. Avisa si ya hay algo con ese
  nombre.
- **Mandar a la papelera** (*Supr*, también el del teclado numérico):
  pregunta antes (*Enter* acepta); se puede recuperar desde *Papelera*. Si
  el disco no tiene papelera (algunos pendrives o carpetas de red), lo dice.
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
  con *Ctrl* se copia y con *Mayús* se mueve. Si se arrastran varios, el
  dibujo que acompaña al puntero muestra hasta tres íconos apilados y un
  globito con la cantidad. Al llegar con el arrastre
  al borde de arriba o de abajo de la vista, se desplaza sola (más rápido
  cuanto más cerca del borde) para alcanzar las carpetas que no se ven.
  - **Antes de mover, pregunta**: «¿Mover «x» adentro de «carpeta»?», con
    el destino completo y los botones *Cancelar*, *Copiar* y *Mover*
    (*Enter* mueve, *Esc* cancela). Así un arrastre sin querer no manda
    nada a una carpeta que después no sabés cuál era. Copiar no pregunta.
- **Borrar definitivamente** (*Mayús+Supr*): directo, sin pasar por la
  papelera y **sin preguntar**; no se puede deshacer. Desde el menú o el
  clic derecho sí pregunta, para que un clic de más no borre nada.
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
- **Comprimir** (*Ctrl+Mayús+C*): lo elegido va a un comprimido nuevo en
  la misma carpeta. Se elige el nombre y el formato: `.tar.gz` (el de
  siempre en Linux), `.tar.xz` (más chico), `.tar.bz2`, `.zip` (para
  Windows y Mac) o `.7z` (si está 7-Zip). El último formato usado queda
  elegido para la próxima vez.
- **Extraer aquí** (*Ctrl+Mayús+E*) y **Extraer en…** (*Ctrl+Mayús+X*):
  `.tar`, `.tar.gz`/`.tgz`, `.tar.xz`, `.tar.bz2`, `.tar.zst`, `.zip`, `.7z`,
  `.rar` (con 7-Zip) y archivos sueltos `.gz`, `.xz`, `.bz2`, `.zst`.
  - Si adentro hay una sola cosa (una carpeta o un archivo), queda tal
    cual; si hay varias, van a una carpeta con el nombre del comprimido.
    Nunca se mezcla con lo que ya había ni se pisa nada: si el nombre
    existe, queda «Fotos (2)».
  - Con varios comprimidos elegidos, cada uno es una tarea aparte.
- **Abrir con Xarchiver** (*Ctrl+Mayús+A*), para mirar adentro de un
  comprimido sin extraerlo (o con Engrampa, File Roller o Ark, el que
  haya).
- **Comprimir y extraer son tareas como las copias**: la misma ventana de
  progreso, con **Pausar** (el programa se detiene de verdad) y
  **Cancelar**, y la pestaña con el resultado al terminar.
  - **Integridad**: el comprimido se arma con un nombre oculto, se
    **verifica** entero (`gzip -t`, `xz -t`, `unzip -t`, `7z t`) y recién
    entonces toma su nombre. Si falla o se cancela, no queda nada a medias.
  - Al extraer, todo va primero a una carpeta oculta en el destino; si
    algo falla, se borra entera y se muestra el error del programa.
  - Usa `tar`, `gzip`, `xz`, `bzip2`, `zip`, `unzip` y `7z`, que ya están en
    cualquier Linux (7-Zip es opcional).
- **Terminal abajo** (*F4*, o *Ver → Terminal*), en la carpeta de la
  pestaña:
  - Con **vte2** (VTE 0.28, la de GTK2) es una terminal de verdad dentro de
    la ventana. Un `cd` en la terminal lleva la pestaña a esa carpeta.
  - **La terminal no se mueve sola al navegar**: podés ir a otra carpeta
    (por ejemplo a copiar una ruta con *Ctrl+Alt+C* para un `rsync`) sin
    perder lo que estabas escribiendo. Para llevarla a la carpeta de la
    pestaña: *Mayús+F4* (*Ver → Llevar la terminal a esta carpeta*, también
    desde adentro de la terminal), o mostrarla con *F4* si estaba
    escondida. Si preferís que la siga siempre, *Ver → La terminal sigue a
    la carpeta* (*Ctrl+Alt+F*; se guarda en `terminal_follow`). En los dos
    casos el `cd` se escribe solo si el shell está esperando un comando
    (si corre un programa, como un `ssh`, no se la toca) y borra lo que
    hubiera a medio escribir.
  - Con el foco en la terminal, las teclas son de la terminal: *Ctrl+C*
    corta un programa (no copia archivos) y *Supr* borra una letra.
  - *F4*: si la terminal no está, aparece; si está, el foco va a ella; si
    ya estás escribiendo en ella, se esconde (el shell sigue vivo y al
    volver está igual). `exit` la cierra.
  - Sin vte2 se usa un **xterm** metido en la ventana, sin dependencias
    nuevas. Va a la carpeta de la pestaña igual que con vte2: se le
    escribe el `cd` (con teclas
    simuladas; por eso el xterm se abre con `allowSendEvents`), y si corre
    un programa (un `ssh`, un editor) no se lo toca. Un `cd` en el xterm
    lleva la pestaña atrás. Como xterm no maneja el foco por su cuenta
    dentro de otra ventana, CrowFiler se lo da: al abrirla con *F4* o con
    un clic adentro, el cursor se enciende y se escribe ahí; un clic en
    los archivos devuelve el teclado a la ventana. Solo toca el foco
    cuando el clic cae de verdad en el xterm: nunca se lo saca a otra
    aplicación que esté encima. *F4* adentro del xterm la esconde.
  - **Copiar y pegar**: lo que se marca con el mouse se pega con el botón
    del medio (también desde y hacia otras aplicaciones), y *Ctrl+Mayús+C*
    / *Ctrl+Mayús+V* usan el portapapeles. Al costado hay tres botones:
    *Copiar* (lo marcado, al portapapeles), *Pegar* (el portapapeles) y
    *Pegar la selección* (lo último marcado con el mouse, como el botón
    del medio; *Mayús+Insert*).
  - **Apariencia** (*Ver → Apariencia de la terminal*, *Ctrl+Mayús+F4*):
    color del texto y del fondo, letra (familia, estilo y tamaño) y
    esquemas listos (Tango oscuro, claro, fósforo verde, ámbar, Solarized
    oscuro, blanco sobre negro), con una muestra. Con vte2 cambia al
    instante; el xterm se vuelve a abrir. Se guarda en `terminal_fg`,
    `terminal_bg` y `terminal_font`. La altura se recuerda, y si estaba
    abierta al salir, vuelve.
- **Abrir una terminal aquí** (*Ctrl+Alt+T*): la terminal del escritorio
  (`x-terminal-emulator`, `xfce4-terminal`, `mate-terminal`, `lxterminal`…
  o la que pongas en `terminal_command`) en la carpeta actual. Sobre una
  carpeta elegida, *Abrir en una terminal* (*Ctrl+Mayús+T*) la abre ahí.
- **Filtrar** (*Ctrl+F*): mientras escribís, quedan solo los nombres que
  contienen ese texto, sin importar mayúsculas ni tildes («arbol» encuentra
  «Árbol»). *Enter* o *↓* van a los archivos con el filtro puesto; *Esc* lo
  quita. Cada pestaña tiene el suyo y al cambiar de carpeta se va solo.
- **Buscar archivos** (*Ctrl+Mayús+F*), al estilo `find`: una ventanita
  con los criterios y los resultados en una **pestaña nueva**, en vista
  detallada con una columna **Carpeta** (relativa a donde se buscó).
  - **Nombre**: parte del nombre o comodines (`*.pdf`, `foto??.jpg`), varios
    separados por `;` (`*.jpg; *.png`). Sin importar mayúsculas ni tildes,
    salvo que marques *Distinguir mayúsculas*.
  - **Con el texto**: solo los archivos que lo tienen adentro, como `grep`.
  - **Expresión regular**: el nombre y el texto pasan a ser expresiones
    regulares (como `find -regex` y `grep -E`); si está mal escrita, avisa
    antes de buscar.
  - **Tipo** (archivos, carpetas), **tamaño** (al menos / como mucho, en
    bytes, KB, MB o GB), **modificado** (en los últimos N días / hace más de
    N días).
  - **Subcarpetas, hasta N niveles** (0: todas, como `find -maxdepth`),
    **incluir ocultos** y **no salir de este disco** (como `find -xdev`).
    Nunca entra en `/proc`, `/sys`, `/dev` ni `/run`, ni sigue los enlaces a
    carpetas; corta en 50 000 resultados.
  - Busca en un hilo aparte y los resultados van apareciendo; la barra de
    estado dice cuántos van y por qué carpeta anda. *Esc* la detiene (queda
    lo encontrado) y *F5* la repite.
  - En la pestaña de resultados funciona todo: abrir, abrir con, copiar,
    cortar, arrastrar, renombrar, papelera, borrar, comprimir, propiedades.
    Lo que se borra o se mueve se va de la lista.
  - **Abrir la carpeta donde está** (*Ctrl+Alt+O*): la carpeta del
    resultado en una pestaña nueva, con el archivo marcado.
  - *Ctrl+Mayús+F* desde una búsqueda la cambia en la misma pestaña; la
    ventanita recuerda los criterios de la anterior.
- **Atajos de teclado** (*F1*): la lista de todos, armada a partir de los
  menús (así nunca queda desactualizada), más los del panel, la terminal
  y la búsqueda.
- **Barra de ubicación**: se puede escribir una ruta, `~/algo`, una ruta
  relativa o una URI (`trash:///`, `sftp://…`). Si es la ruta de un
  archivo, se abre su carpeta con el archivo marcado. Se llega con *Ctrl+L*.
- **Navegación**:
  - *Alt+←* / *Alt+→* y los botones laterales del mouse para atrás y
    adelante.
  - *Alt+↑* o *Retroceso* para subir; al subir queda marcada la carpeta de
    la que venías.
  - *Alt+Inicio* para ir a la carpeta personal y *F5* para actualizar.
- **Panel lateral** (*F9*; *Ctrl+F6* pone el foco ahí), con íconos de 16 px:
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
  seleccionados y cuánto pesan, y el espacio libre del disco. Con uno solo
  elegido, como en PCManFM, su nombre, tamaño y tipo: «notas.txt» (3,2 KB,
  documento de texto sin formato).
- **Archivos de más de 2 GB** también en 32 bits (`-D_FILE_OFFSET_BITS=64`).
- Recuerda la vista, el tamaño de los íconos, las miniaturas, el orden, los
  ocultos, el panel, la terminal, el último formato de compresión y el
  tamaño de la ventana en `~/.config/crowfiler/crowfiler.conf`.

<p align="center"><img src="data/screenshots/miniaturas.png" alt="Miniaturas a 128 px" width="640"></p>

<p align="center"><img src="data/screenshots/menu.png" alt="Menú del clic derecho" width="520"></p>

<p align="center"><img src="data/screenshots/progreso.png" alt="Copia en pausa" width="520"></p>

<p align="center"><img src="data/screenshots/panel.png" alt="Panel lateral con un pendrive" width="520"></p>

<p align="center"><img src="data/screenshots/terminal.png" alt="La terminal de abajo siguiendo a la pestaña" width="640"></p>

| Comprimir | Comprimiendo, en pausa | Extraer |
|---|---|---|
| <img src="data/screenshots/comprimir.png" width="260" alt="Diálogo de comprimir"> | <img src="data/screenshots/progreso-comprimir.png" width="260" alt="Comprimiendo en pausa"> | <img src="data/screenshots/comprimidos.png" width="260" alt="Menú de un comprimido"> |

| Buscar archivos | Los resultados, en una pestaña |
|---|---|
| <img src="data/screenshots/buscar.png" width="390" alt="Buscar archivos"> | <img src="data/screenshots/buscar-resultados.png" width="390" alt="Resultados de la búsqueda"> |

| Atajos de teclado (F1) |
|---|
| <img src="data/screenshots/atajos.png" width="390" alt="Atajos de teclado"> |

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
| `tar`, `gzip`, `xz`, `bzip2`, `zip`, `unzip` | a / ap | comprimir y extraer |
| `p7zip` | SlackBuilds.org | `.7z` y `.rar` (opcional) |
| `vte2` | SlackBuilds.org | la terminal de abajo integrada (opcional; sin ella, `xterm`) |
| `xterm`, `libX11`, `libXi` | x | la terminal de abajo si no hay vte2 (Xlib y XInput2 manejan el foco del teclado) |
| `xarchiver` | SlackBuilds.org | mirar adentro de un comprimido (opcional) |
| `gcc`, `make`, `pkg-config` | d | compilar |
| `gettext-tools` | d | traducciones (opcional) |

Todo viene en la instalación completa de Slackware 15.0 (GTK+ 2.24.33,
GLib 2.70). CrowFiler no usa nada de GLib más nuevo que la 2.70:
`make check-glib` lo comprueba.

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config gettext libgtk2.0-dev gvfs
sudo apt install zip unzip xterm          # comprimir y extraer; la terminal de abajo
sudo apt install libx11-dev libxi-dev     # sin vte: el foco del teclado del xterm
sudo apt install ffmpegthumbnailer        # opcional: miniaturas de videos
sudo apt install p7zip-full xarchiver     # opcional: .7z y .rar; mirar comprimidos
sudo apt install libvte-dev               # opcional: la terminal integrada (VTE 0.28)
```

`libvte-dev` es VTE 0.28, la versión para GTK2 (está en Ubuntu 24.04). Si
tu versión no la trae, CrowFiler usa `xterm` para la terminal de abajo.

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

`make` usa vte2 si está instalada (lo dice `pkg-config vte`); `make VTE=no`
compila sin ella, con el xterm de respaldo. El SlackBuild hace lo mismo:
si instalaste `vte2` de SlackBuilds.org antes, la terminal queda integrada.

**Paquete de Slackware (SlackBuild)**

```sh
./install.sh --package
```

Eso usa `slackbuild/build-all.sh`, que arma el `.tgz` de CrowFiler con
`slackbuild/crowfiler.SlackBuild` y lo instala con `upgradepkg`. Los
paquetes quedan en `/tmp`. El SlackBuild detecta solo si la máquina es
i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org, con `crowfiler-0.6.0.tar.gz` en `slackbuild/`.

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
| Português (Brasil) | `pt` |
| Français | `fr` |
| Italiano | `it` |
| Deutsch | `de` |

CrowFiler usa el idioma del sistema (`LANG`). Para probar otro sin cambiar
nada:

```sh
LANGUAGE=fr crowfiler
```

Las traducciones están en `po/` y se compilan con `msgfmt` (paquete
`gettext-tools` en Slackware, `gettext` en Debian/Ubuntu). Sin él, el
programa se compila igual, pero solo en inglés. Si el idioma del sistema
no está en la lista, aparece en inglés. Las correcciones son bienvenidas:
se editan en `po/LANG.po` y se prueban con `make` y `./crowfiler`. Para
agregar un idioma:

```sh
msginit -i po/crowfiler.pot -o po/nl.po -l nl_NL.UTF-8   # crear y traducir
echo nl >> po/LINGUAS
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
| `F2` | Renombrar | `Supr` | Mandar a la papelera (pregunta) |
| `Mayús+Supr` | Borrar definitivamente (sin preguntar) | `Ctrl` / `Mayús` al soltar | Copiar / mover |
| `Ctrl+Mayús+N` | Carpeta nueva | `Ctrl+A` | Seleccionar todo |
| `Ctrl+T` / `Ctrl+W` | Abrir / cerrar pestaña | `Ctrl+N` | Ventana nueva |
| `Ctrl+Tab`, `Ctrl+AvPág` | Pestaña siguiente | `Alt+1…9` | Ir a la pestaña |
| `Alt+←` / `Alt+→` | Atrás / adelante | `Alt+↑`, `Retroceso` | Subir |
| `Alt+Inicio` | Carpeta personal | `Ctrl+L` | Escribir la ubicación |
| `Ctrl+1` / `2` / `3` | Íconos / detallada / compacta | `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Tamaño de los íconos |
| `Ctrl+M` | Miniaturas | `Ctrl+H` | Archivos ocultos |
| `Ctrl+Alt+1` / `2` / `3` | Espaciado compacto / normal / amplio | | |
| `F9` | Panel lateral | `F5` | Actualizar |
| `Ctrl+Alt+H` | Barra de herramientas compacta | | |
| `Ctrl+D` | Agregar a marcadores | `Ctrl+F6` | Ir al panel lateral |
| `Ctrl+E` (en el panel) | Expulsar el dispositivo | `Alt+↑` / `Alt+↓` (en el panel) | Subir / bajar el marcador |
| `Ctrl+Mayús+C` | Comprimir | `Ctrl+Mayús+A` | Abrir con Xarchiver |
| `Ctrl+Mayús+E` | Extraer aquí | `Ctrl+Mayús+X` | Extraer en… |
| `F4` | Terminal abajo | `Ctrl+Alt+T` | Abrir una terminal aquí |
| `Ctrl+Mayús+F4` | Apariencia de la terminal | | |
| `Ctrl+Mayús+C` / `V` (en la terminal) | Copiar / pegar | `Ctrl+F` | Filtrar la carpeta |
| `Ctrl+Mayús+F` | Buscar archivos (al estilo find) | `F1` | Atajos de teclado |
| `Ctrl+Alt+O` (en una búsqueda) | Abrir la carpeta donde está | `Esc` (en una búsqueda) | Detener la búsqueda |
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
6. ~~Extras: terminal abajo (*F4*, con vte2 o xterm) y terminal externa,
   comprimir y extraer en segundo plano con verificación, filtrar y buscar
   en las subcarpetas, ventana de atajos (*F1*)~~ ✔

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
src/archive.c   comprimir y extraer (tar, zip, 7z) como tareas, con pausa y
                verificación
src/term.c      terminal de abajo (vte2 o xterm) y terminal externa
src/find.c      buscar al estilo find (criterios, hilo, pestaña de resultados)
src/shortcuts.c Ayuda → Atajos de teclado, armada desde los menús
src/clip.c      portapapeles (formato de GNOME/Thunar) y arrastrar y soltar
src/props.c     propiedades: general (tamaño en segundo plano) y permisos
src/util.c      íconos (con caché), formatos, rutas, abrir con la app asociada
src/prefs.c     preferencias (~/.config/crowfiler/crowfiler.conf)
src/celltext.c  el nombre bajo el ícono: renglones con «…», sin guiones
src/exo/        la vista de íconos de PCManFM (ExoIconView de libfm, LGPL 2+)
```

## Ícono

Hay dos dibujos, los dos en `data/icons/make_icons.py`, el mismo archivo en
los ocho programas de la familia, así todos siguen siendo del mismo juego
(estilo GNUstep / WindowMaker: luz arriba a la izquierda, sombra suave y
contorno fino):

- **El ícono** (`crowfiler.svg` y PNG de 16 a 256 px): la carpeta amarilla, en
  grande y llenando el cuadrado, con el cuervo chico abajo a la izquierda. De
  16 a 24 px va sin el animalito y con el contorno más grueso. Es el de la
  ventana, la barra de tareas, el menú y el dock de WindowMaker: cada programa
  de la familia tiene su forma y su color, para reconocerlo de un vistazo.
- **El logo** (`crowfiler-logo.svg` y PNG de 48 a 256 px): el animal grande, de
  perfil, con su objeto. Va en *Ayuda → Acerca de* y en este README.

<p align="center"><img src="data/icons/hicolor/48x48/apps/crowfiler.png" alt="ícono a 48 px" width="48" height="48"> &nbsp; <img src="data/icons/hicolor/24x24/apps/crowfiler.png" alt="ícono a 24 px" width="24" height="24"> &nbsp; <img src="data/icons/hicolor/16x16/apps/crowfiler.png" alt="ícono a 16 px" width="16" height="16"> &nbsp; &nbsp; &nbsp; <img src="data/icons/hicolor/64x64/apps/crowfiler-logo.png" alt="logo" width="64" height="64"></p>
<p align="center"><sub>El ícono a 48, 24 y 16 px (como en la barra de tareas) y el logo.</sub></p>

Para retocarlos se edita ese archivo y se corre `make icons`.
Necesita `rsvg-convert` (librsvg, serie l de Slackware; `librsvg2-bin` en
Debian/Ubuntu). `python3 data/icons/make_icons.py --hoja logos.png` dibuja
los ocho juntos, íconos y logos.

## Apoyá el proyecto

Este programa y los demás de la familia son software libre, hechos en
Uruguay en mis ratos libres. Si te sirven y querés ayudar a que la manada
siga creciendo, podés hacer una donación por PayPal:

<p align="center"><a href="https://www.paypal.com/donate/?hosted_button_id=79X56QG5C8SQ6"><img src="https://img.shields.io/badge/Donar_con-PayPal-00457C?style=for-the-badge" alt="Donar con PayPal"></a></p>

También ayuda mucho avisar de errores, proponer mejoras o sumar una
traducción. ¡Gracias!

## Licencia

Código: GNU GPL v3 o posterior (ver `COPYING`). Copyright © 2026 Santiago Roland Alvarez (@asterismo).
Ícono: CC BY-SA 4.0.

La vista de íconos de `src/exo/` es ExoIconView, de libexo (Xfce), en la
versión que mantiene libfm (LXDE) para PCManFM, con licencia LGPL 2 o
posterior; ver `src/exo/README`.
