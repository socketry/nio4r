/*
 * Copyright (c) 2011 Tony Arcieri. Distributed under the MIT License. See
 * LICENSE.txt for further details.
 */

#ifndef NIO4R_H
#define NIO4R_H

#include "libev.h"
#include "ruby.h"
#include "ruby/io.h"
#include "ruby/thread.h"

#ifndef HAVE_RB_GC_MARK_MOVABLE
#define rb_gc_mark_movable rb_gc_mark
#endif

struct NIO_Selector {
    struct ev_loop *ev_loop;
    struct ev_timer timer; /* for timeouts */
    struct ev_io wakeup;

    int ready_count;
    int closed, selecting, has_block;
    int running; /* The number of (nested) calls to ev_run */
    int wakeup_reader, wakeup_writer;
    volatile int wakeup_fired;
    volatile int wakeup_pending;

    VALUE selectables;
    VALUE lock;
    VALUE lock_holder;
    VALUE ready_array;
};

struct NIO_callback_data {
    VALUE *monitor;
    struct NIO_Selector *selector;
};

struct NIO_Monitor {
    VALUE self;
    VALUE io;
    VALUE interests_sym;
    VALUE selector_obj;
    VALUE value;
    int interests, revents;
    struct ev_io ev_io;
    struct NIO_Selector *selector;
};

struct NIO_ByteBuffer {
    char *buffer;
    int position, limit, capacity, mark;
};

struct NIO_Selector *NIO_Selector_unwrap(VALUE selector);

/* Internal monitor lifecycle helpers shared with NIO::Selector */
VALUE NIO_Monitor_new_internal(VALUE io, VALUE interests, VALUE selector_obj);
void NIO_Monitor_close_internal(VALUE monitor_obj, int deregister);

/* Add a monitor to the selector, which keeps it alive while it's registered */
void NIO_Selector_add_monitor(VALUE selector, VALUE io, VALUE monitor);

/* Start watching for events. The monitor must already be kept alive by the selector */
void NIO_Monitor_start(VALUE monitor, VALUE selector);

/* Thunk between libev callbacks in NIO::Monitors and NIO::Selectors */
void NIO_Selector_monitor_callback(struct ev_loop *ev_loop, struct ev_io *io, int revents);

#endif /* NIO4R_H */
