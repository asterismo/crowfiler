/* jobs-priv.h - la tarea en segundo plano, compartida por jobs.c y
 * archive.c (comprimir y extraer usan la misma ventana de progreso, la
 * misma pausa y el mismo final)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef JOBS_PRIV_H
#define JOBS_PRIV_H

#include "crowfiler.h"

typedef enum { ASK_NONE, ASK_CONFLICT, ASK_ERROR } AskKind;
enum { ANS_CANCEL, ANS_REPLACE, ANS_SKIP, ANS_KEEP_BOTH, ANS_RENAME };

typedef struct {
    JobKind       kind;
    GList        *sources;      /* GFile* */
    GFile        *dest;         /* carpeta de destino (no en JOB_DELETE) */
    GCancellable *cancel;
    GtkWindow    *parent;

    GMutex        lock;
    GCond         cond;
    /* avance (con lock) */
    goffset       bytes_total, bytes_done, cur_done;
    guint         files_total, files_done;
    char         *current;      /* nombre que se está procesando */
    gboolean      scanning, finished;
    gint64        start_us;
    gboolean      paused;
    gint64        paused_us;     /* tiempo en pausa, fuera del cálculo de velocidad */
    gint64        pause_since;
    /* preguntas al hilo principal (con lock) */
    AskKind       ask;
    char         *ask_src, *ask_dst, *ask_msg;
    gboolean      ask_is_dir;
    goffset       ask_src_size, ask_dst_size;
    guint64       ask_src_mtime, ask_dst_mtime;
    char         *ask_newname;   /* respuesta ANS_RENAME: el nombre elegido */
    int           answer;
    int           conflict_all;   /* respuesta para "hacer lo mismo con todos" */
    gboolean      skip_errors;
    /* resultado */
    int           errors;
    char         *first_error;
    GList        *created;      /* nombres creados en dest, para seleccionar */

    /* comprimir y extraer (archive.c) */
    int           arc_fmt;       /* ArcFormat al comprimir */
    char         *arc_name;      /* nombre del comprimido nuevo */
    gboolean      verifying;     /* probando el comprimido recién hecho */

    /* ventana (solo hilo principal) */
    GtkWidget    *win, *title, *from, *to, *label, *bar, *detail, *pause;
    guint         timer;
    gboolean      shown;
} Job;

/* jobs.c */
void note_error(Job *j, const char *msg);

/* archive.c: corre en el hilo de la tarea */
void archive_run(Job *j);

#endif
