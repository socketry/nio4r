/*
 * Copyright (c) 2011 Tony Arcieri. Distributed under the MIT License. See
 * LICENSE.txt for further details.
 */

#include "nio4r.h"
#ifdef HAVE_RUBYSIG_H
#include "rubysig.h"
#endif

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#else
#include <io.h>
#endif

#include <assert.h>
#include <errno.h>
#include <fcntl.h>

static VALUE mNIO = Qnil;
static VALUE cNIO_Monitor = Qnil;
static VALUE cNIO_Selector = Qnil;

static VALUE sym_epoll = Qnil;
static VALUE sym_poll = Qnil;
static VALUE sym_kqueue = Qnil;
static VALUE sym_select = Qnil;
static VALUE sym_port = Qnil;
static VALUE sym_linuxaio = Qnil;
static VALUE sym_io_uring = Qnil;
static VALUE sym_unknown = Qnil;

static ID id_close;
static ID id_inspect;

/* Allocator/deallocator */
static VALUE NIO_Selector_allocate(VALUE klass);
static void NIO_Selector_mark(void *data);
#ifdef HAVE_RB_GC_MARK_MOVABLE
static void NIO_Selector_compact(void *data);
#endif
static void NIO_Selector_shutdown(struct NIO_Selector *selector);
static void NIO_Selector_destroy(struct NIO_Selector *selector);
static void NIO_Selector_free(void *data);
static size_t NIO_Selector_memsize(const void *data);

/* Class methods */
static VALUE NIO_Selector_supported_backends(VALUE klass);

/* Instance methods */
static VALUE NIO_Selector_initialize(int argc, VALUE *argv, VALUE self);
static VALUE NIO_Selector_backend(VALUE self);
static VALUE NIO_Selector_register(VALUE self, VALUE selectable, VALUE interest);
static VALUE NIO_Selector_deregister(VALUE self, VALUE io);
static VALUE NIO_Selector_is_registered(VALUE self, VALUE io);
static VALUE NIO_Selector_select(int argc, VALUE *argv, VALUE self);
static VALUE NIO_Selector_wakeup(VALUE self);
static VALUE NIO_Selector_close(VALUE self);
static VALUE NIO_Selector_closed(VALUE self);
static VALUE NIO_Selector_is_empty(VALUE self);

/* Internal functions */
static VALUE NIO_Selector_synchronize(VALUE self, VALUE (*func)(VALUE arg), VALUE arg);
static VALUE NIO_Selector_unlock(VALUE lock);
static VALUE NIO_Selector_add_monitor_synchronized(VALUE arg);
static VALUE NIO_Selector_deregister_synchronized(VALUE arg);
static VALUE NIO_Selector_select_synchronized(VALUE arg);
static VALUE NIO_Selector_close_synchronized(VALUE arg);
static VALUE NIO_Selector_closed_synchronized(VALUE arg);

static int NIO_Selector_run(struct NIO_Selector *selector, VALUE timeout);
static void NIO_Selector_timeout_callback(struct ev_loop *ev_loop, struct ev_timer *timer, int revents);
static void NIO_Selector_wakeup_callback(struct ev_loop *ev_loop, struct ev_io *io, int revents);

/* Default number of slots in the buffer for selected monitors */
#define INITIAL_READY_BUFFER 32

/* Ruby 1.8 needs us to busy wait and run the green threads scheduler every 10ms */
#define BUSYWAIT_INTERVAL 0.01

/* Selectors wait for events */
void Init_NIO_Selector(void)
{
    mNIO = rb_define_module("NIO");
    cNIO_Selector = rb_define_class_under(mNIO, "Selector", rb_cObject);
    rb_define_alloc_func(cNIO_Selector, NIO_Selector_allocate);

    rb_define_singleton_method(cNIO_Selector, "backends", NIO_Selector_supported_backends, 0);
    rb_define_method(cNIO_Selector, "initialize", NIO_Selector_initialize, -1);
    rb_define_method(cNIO_Selector, "backend", NIO_Selector_backend, 0);
    rb_define_method(cNIO_Selector, "register", NIO_Selector_register, 2);
    rb_define_method(cNIO_Selector, "deregister", NIO_Selector_deregister, 1);
    rb_define_method(cNIO_Selector, "registered?", NIO_Selector_is_registered, 1);
    rb_define_method(cNIO_Selector, "select", NIO_Selector_select, -1);
    rb_define_method(cNIO_Selector, "wakeup", NIO_Selector_wakeup, 0);
    rb_define_method(cNIO_Selector, "close", NIO_Selector_close, 0);
    rb_define_method(cNIO_Selector, "closed?", NIO_Selector_closed, 0);
    rb_define_method(cNIO_Selector, "empty?", NIO_Selector_is_empty, 0);

    cNIO_Monitor = rb_define_class_under(mNIO, "Monitor", rb_cObject);

    sym_epoll = ID2SYM(rb_intern("epoll"));
    sym_poll = ID2SYM(rb_intern("poll"));
    sym_kqueue = ID2SYM(rb_intern("kqueue"));
    sym_select = ID2SYM(rb_intern("select"));
    sym_port = ID2SYM(rb_intern("port"));
    sym_linuxaio = ID2SYM(rb_intern("linuxaio"));
    sym_io_uring = ID2SYM(rb_intern("io_uring"));
    sym_unknown = ID2SYM(rb_intern("unknown"));

    id_close = rb_intern("close");
    id_inspect = rb_intern("inspect");
}

static const rb_data_type_t NIO_Selector_type = {
    .wrap_struct_name = "NIO::Selector",
    .function = {
        .dmark = NIO_Selector_mark,
        .dfree = NIO_Selector_free,
        .dsize = NIO_Selector_memsize,
#ifdef HAVE_RB_GC_MARK_MOVABLE
        .dcompact = NIO_Selector_compact,
#endif
    },
    .flags = RUBY_TYPED_WB_PROTECTED // Don't free immediately because of shutdown
};

/* Create the libev event loop and incoming event buffer */
static VALUE NIO_Selector_allocate(VALUE klass)
{
    struct NIO_Selector *selector;
    int fds[2];

    /* Use a pipe to implement the wakeup mechanism. I know libev provides
       async watchers that implement this same behavior, but I'm getting
       segvs trying to use that between threads, despite claims of thread
       safety. Pipes are nice and safe to use between threads.

       Note that Java NIO uses this same mechanism */
    if (pipe(fds) < 0) {
        rb_sys_fail("pipe");
    }

    /* Use non-blocking reads/writes during wakeup, in case the buffer is full */
    if (fcntl(fds[0], F_SETFL, O_NONBLOCK) < 0 || fcntl(fds[1], F_SETFL, O_NONBLOCK) < 0) {
        rb_sys_fail("fcntl");
    }

    VALUE obj = TypedData_Make_Struct(klass, struct NIO_Selector, &NIO_Selector_type, selector);
    /* Defer initializing the loop to #initialize */
    selector->ev_loop = 0;

    ev_init(&selector->timer, NIO_Selector_timeout_callback);

    selector->wakeup_reader = fds[0];
    selector->wakeup_writer = fds[1];

    ev_io_init(&selector->wakeup, NIO_Selector_wakeup_callback, selector->wakeup_reader, EV_READ);
    selector->wakeup.data = (void *)selector;

    selector->closed = selector->selecting = selector->running = 0;
    selector->wakeup_fired = selector->wakeup_pending = selector->ready_count = 0;
    RB_OBJ_WRITE(obj, &selector->selectables, Qnil);
    RB_OBJ_WRITE(obj, &selector->lock, Qnil);
    RB_OBJ_WRITE(obj, &selector->lock_holder, Qnil);
    RB_OBJ_WRITE(obj, &selector->ready_array, Qnil);
    return obj;
}

struct NIO_Selector *NIO_Selector_unwrap(VALUE self)
{
    struct NIO_Selector *selector;
    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    return selector;
}

static void NIO_Selector_mark(void *data)
{
    struct NIO_Selector *selector = (struct NIO_Selector *)data;
    rb_gc_mark_movable(selector->selectables);
    rb_gc_mark_movable(selector->lock);
    rb_gc_mark_movable(selector->lock_holder);
    rb_gc_mark_movable(selector->ready_array);
}

#ifdef HAVE_RB_GC_MARK_MOVABLE
static void NIO_Selector_compact(void *data)
{
    struct NIO_Selector *selector = (struct NIO_Selector *)data;
    selector->selectables = rb_gc_location(selector->selectables);
    selector->lock = rb_gc_location(selector->lock);
    selector->lock_holder = rb_gc_location(selector->lock_holder);
    selector->ready_array = rb_gc_location(selector->ready_array);
}
#endif

/* Free a Selector's system resources.
   Called by both NIO::Selector#close and the finalizer below */
static void NIO_Selector_shutdown(struct NIO_Selector *selector)
{
    if (selector->closed) {
        return;
    }

    selector->closed = 1;

    /* If the selector is closed by a block given to #select, the event loop is
       still being used, so it's destroyed when ev_run returns */
    if (!selector->running) {
        NIO_Selector_destroy(selector);
    }
}

static void NIO_Selector_destroy(struct NIO_Selector *selector)
{
    close(selector->wakeup_reader);
    close(selector->wakeup_writer);

    if (selector->ev_loop) {
        ev_loop_destroy(selector->ev_loop);
        selector->ev_loop = 0;
    }
}

/* Ruby finalizer for selector objects */
static void NIO_Selector_free(void *data)
{
    struct NIO_Selector *selector = (struct NIO_Selector *)data;
    NIO_Selector_shutdown(selector);
    xfree(selector);
}

static size_t NIO_Selector_memsize(const void *data)
{
    (void)data;
    return sizeof(struct NIO_Selector);
}

/* Return an array of symbols for supported backends */
static VALUE NIO_Selector_supported_backends(VALUE klass)
{
    unsigned int backends = ev_supported_backends();
    VALUE result = rb_ary_new();

    (void)klass;

    if (backends & EVBACKEND_EPOLL) {
        rb_ary_push(result, sym_epoll);
    }

    if (backends & EVBACKEND_POLL) {
        rb_ary_push(result, sym_poll);
    }

    if (backends & EVBACKEND_KQUEUE) {
        rb_ary_push(result, sym_kqueue);
    }

    if (backends & EVBACKEND_SELECT) {
        rb_ary_push(result, sym_select);
    }

    if (backends & EVBACKEND_PORT) {
        rb_ary_push(result, sym_port);
    }

    if (backends & EVBACKEND_LINUXAIO) {
        rb_ary_push(result, sym_linuxaio);
    }

    if (backends & EVBACKEND_IOURING) {
        rb_ary_push(result, sym_io_uring);
    }

    return result;
}

/* Create a new selector. This is more or less the pure Ruby version
   translated into an MRI cext */
static VALUE NIO_Selector_initialize(int argc, VALUE *argv, VALUE self)
{
    VALUE backend;
    struct NIO_Selector *selector;
    unsigned int flags = 0;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    rb_scan_args(argc, argv, "01", &backend);

    if (backend != Qnil) {
        if (!rb_ary_includes(NIO_Selector_supported_backends(CLASS_OF(self)), backend)) {
            rb_raise(rb_eArgError, "unsupported backend: %s", RSTRING_PTR(rb_funcall(backend, id_inspect, 0)));
        }

        if (backend == sym_epoll) {
            flags = EVBACKEND_EPOLL;
        } else if (backend == sym_poll) {
            flags = EVBACKEND_POLL;
        } else if (backend == sym_kqueue) {
            flags = EVBACKEND_KQUEUE;
        } else if (backend == sym_select) {
            flags = EVBACKEND_SELECT;
        } else if (backend == sym_port) {
            flags = EVBACKEND_PORT;
        } else if (backend == sym_linuxaio) {
            flags = EVBACKEND_LINUXAIO;
        } else if (backend == sym_io_uring) {
            flags = EVBACKEND_IOURING;
        } else {
            rb_raise(rb_eArgError, "unsupported backend: %s", RSTRING_PTR(rb_funcall(backend, id_inspect, 0)));
        }
    }

    /* Ensure the selector loop has not yet been initialized */
    assert(!selector->ev_loop);

    selector->ev_loop = ev_loop_new(flags);
    if (!selector->ev_loop) {
        rb_raise(rb_eIOError, "error initializing event loop");
    }

    ev_io_start(selector->ev_loop, &selector->wakeup);

    RB_OBJ_WRITE(self, &selector->selectables, rb_hash_new());
    RB_OBJ_WRITE(self, &selector->lock, rb_mutex_new());
    RB_OBJ_WRITE(self, &selector->lock_holder, Qnil);

    return Qnil;
}

static VALUE NIO_Selector_backend(VALUE self)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    if (selector->closed) {
        rb_raise(rb_eIOError, "selector is closed");
    }

    switch (ev_backend(selector->ev_loop)) {
        case EVBACKEND_EPOLL:
            return sym_epoll;
        case EVBACKEND_POLL:
            return sym_poll;
        case EVBACKEND_KQUEUE:
            return sym_kqueue;
        case EVBACKEND_SELECT:
            return sym_select;
        case EVBACKEND_PORT:
            return sym_port;
        case EVBACKEND_LINUXAIO:
            return sym_linuxaio;
        case EVBACKEND_IOURING:
            return sym_io_uring;
    }

    return sym_unknown;
}

/* Synchronize around a reentrant selector lock */
static VALUE NIO_Selector_synchronize(VALUE self, VALUE (*func)(VALUE arg), VALUE arg)
{
    struct NIO_Selector *selector;
    VALUE current_thread;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    current_thread = rb_thread_current();

    if (selector->lock_holder != current_thread) {
        rb_mutex_lock(selector->lock);
        RB_OBJ_WRITE(self, &selector->lock_holder, current_thread);

        /* We've acquired the lock, so ensure we unlock it */
        return rb_ensure(func, arg, NIO_Selector_unlock, self);
    } else {
        /* We already hold the selector lock, so no need to unlock it */
        return func(arg);
    }
}

/* Unlock the selector mutex */
static VALUE NIO_Selector_unlock(VALUE self)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    RB_OBJ_WRITE(self, &selector->lock_holder, Qnil);
    rb_mutex_unlock(selector->lock);

    return Qnil;
}

/* Register an IO object with the selector for the given interests */
static VALUE NIO_Selector_register(VALUE self, VALUE io, VALUE interests)
{
    VALUE args[3] = {io, interests, self};

    /* The monitor adds itself to the selector */
    return rb_class_new_instance(3, args, cNIO_Monitor);
}

void NIO_Selector_add_monitor(VALUE self, VALUE io, VALUE monitor)
{
    VALUE args[3] = {self, io, monitor};

    if (NIO_Selector_unwrap(self)->lock == Qnil) {
        rb_raise(rb_eIOError, "selector is not initialized");
    }

    NIO_Selector_synchronize(self, NIO_Selector_add_monitor_synchronized, (VALUE)args);
}

/* Internal implementation of add_monitor after acquiring mutex */
static VALUE NIO_Selector_add_monitor_synchronized(VALUE _args)
{
    VALUE self, io, monitor;
    struct NIO_Selector *selector;

    VALUE *args = (VALUE *)_args;
    self = args[0];
    io = args[1];
    monitor = args[2];

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    if (selector->closed) {
        rb_raise(rb_eIOError, "selector is closed");
    }

    if (rb_hash_lookup2(selector->selectables, io, Qundef) != Qundef) {
        rb_raise(rb_eArgError, "this IO is already registered with selector");
    }

    rb_hash_aset(selector->selectables, io, monitor);
    NIO_Monitor_start(monitor, self);

    return Qnil;
}

/* Deregister an IO object from the selector */
static VALUE NIO_Selector_deregister(VALUE self, VALUE io)
{
    VALUE args[2] = {self, io};
    return NIO_Selector_synchronize(self, NIO_Selector_deregister_synchronized, (VALUE)args);
}

/* Internal implementation of deregister after acquiring mutex */
static VALUE NIO_Selector_deregister_synchronized(VALUE _args)
{
    VALUE self, io, monitor;
    struct NIO_Selector *selector;

    VALUE *args = (VALUE *)_args;
    self = args[0];
    io = args[1];

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);
    monitor = rb_hash_delete(selector->selectables, io);

    if (monitor != Qnil) {
        rb_funcall(monitor, id_close, 1, Qfalse);
    }

    return monitor;
}

/* Is the given IO object registered with the selector */
static VALUE NIO_Selector_is_registered(VALUE self, VALUE io)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    if (!RB_TYPE_P(selector->selectables, T_HASH)) {
        return Qfalse;
    }

    /* Perhaps this should be holding the mutex? */
    return rb_hash_lookup2(selector->selectables, io, Qundef) != Qundef ? Qtrue : Qfalse;
}

/* Select from all registered IO objects */
static VALUE NIO_Selector_select(int argc, VALUE *argv, VALUE self)
{
    VALUE timeout;

    rb_scan_args(argc, argv, "01", &timeout);

    if (timeout != Qnil && NUM2DBL(timeout) < 0) {
        rb_raise(rb_eArgError, "time interval must be positive");
    }

    VALUE args[2] = {self, timeout};
    return NIO_Selector_synchronize(self, NIO_Selector_select_synchronized, (VALUE)args);
}

/* Internal implementation of select with the selector lock held */
static VALUE NIO_Selector_select_synchronized(VALUE _args)
{
    int ready;
    VALUE self, ready_array;
    struct NIO_Selector *selector;

    VALUE *args = (VALUE *)_args;
    self = args[0];

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    if (selector->closed) {
        rb_raise(rb_eIOError, "selector is closed");
    }

    if (!rb_block_given_p()) {
        RB_OBJ_WRITE(self, &selector->ready_array, rb_ary_new());
    }

    ready = NIO_Selector_run(selector, args[1]);

    /* Timeout */
    if (ready < 0) {
        if (!rb_block_given_p()) {
            RB_OBJ_WRITE(self, &selector->ready_array, Qnil);
        }

        return Qnil;
    }

    if (rb_block_given_p()) {
        return INT2NUM(ready);
    } else {
        ready_array = selector->ready_array;
        RB_OBJ_WRITE(self, &selector->ready_array, Qnil);
        return ready_array;
    }
}

struct NIO_Selector_ev_run_arguments {
    struct NIO_Selector *selector;
    int flags;
};

static VALUE NIO_Selector_ev_run(VALUE _arguments)
{
    struct NIO_Selector_ev_run_arguments *arguments = (struct NIO_Selector_ev_run_arguments *)_arguments;

    /* libev is patched to release the GIL when it makes its system call */
    ev_run(arguments->selector->ev_loop, arguments->flags);

    return Qnil;
}

static VALUE NIO_Selector_ev_run_ensure(VALUE _arguments)
{
    struct NIO_Selector *selector = ((struct NIO_Selector_ev_run_arguments *)_arguments)->selector;

    selector->running--;

    /* The selector was closed while the event loop was running */
    if (selector->closed && !selector->running) {
        NIO_Selector_destroy(selector);
    }

    return Qnil;
}

static int NIO_Selector_run(struct NIO_Selector *selector, VALUE timeout)
{
    int ev_run_flags = EVRUN_ONCE;
    int result;
    double timeout_val;

    selector->selecting = 1;
    selector->wakeup_fired = 0;

    if (timeout == Qnil) {
        /* Don't fire a wakeup timeout if we weren't passed one */
        ev_timer_stop(selector->ev_loop, &selector->timer);
    } else {
        timeout_val = NUM2DBL(timeout);
        if (timeout_val == 0) {
            /* If we've been given an explicit timeout of 0, perform a non-blocking
               select operation */
            ev_run_flags = EVRUN_NOWAIT;
        } else {
            selector->timer.repeat = timeout_val;
            ev_timer_again(selector->ev_loop, &selector->timer);
        }
    }

    struct NIO_Selector_ev_run_arguments arguments = {selector, ev_run_flags};
    selector->running++;
    rb_ensure(NIO_Selector_ev_run, (VALUE)&arguments, NIO_Selector_ev_run_ensure, (VALUE)&arguments);

    result = selector->ready_count;
    selector->selecting = selector->ready_count = 0;

    if (result > 0 || selector->wakeup_fired) {
        selector->wakeup_fired = 0;
        return result;
    } else {
        return -1;
    }
}

/* Wake the selector up from another thread */
static VALUE NIO_Selector_wakeup(VALUE self)
{
    struct NIO_Selector *selector;
    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    if (selector->closed) {
        rb_raise(rb_eIOError, "selector is closed");
    }

    selector->wakeup_fired = 1;
#if defined(__GNUC__) || defined(__clang__)
    if (__atomic_exchange_n(&selector->wakeup_pending, 1, __ATOMIC_ACQ_REL) == 0) {
        ssize_t r;
        do {
            r = write(selector->wakeup_writer, "\0", 1);
        } while (r < 0 && errno == EINTR);

#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
        if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
#else
        if (r < 0 && errno != EAGAIN) {
#endif
            __atomic_store_n(&selector->wakeup_pending, 0, __ATOMIC_RELEASE);
        }
    }
#else
    {
        ssize_t r;
        do {
            r = write(selector->wakeup_writer, "\0", 1);
        } while (r < 0 && errno == EINTR);
    }
#endif

    return Qnil;
}

/* Close the selector and free system resources */
static VALUE NIO_Selector_close(VALUE self)
{
    return NIO_Selector_synchronize(self, NIO_Selector_close_synchronized, self);
}

static VALUE NIO_Selector_close_synchronized(VALUE self)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    NIO_Selector_shutdown(selector);

    return Qnil;
}

/* Is the selector closed? */
static VALUE NIO_Selector_closed(VALUE self)
{
    return NIO_Selector_synchronize(self, NIO_Selector_closed_synchronized, self);
}

static VALUE NIO_Selector_closed_synchronized(VALUE self)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    return selector->closed ? Qtrue : Qfalse;
}

/* True if there are monitors on the loop */
static VALUE NIO_Selector_is_empty(VALUE self)
{
    struct NIO_Selector *selector;

    TypedData_Get_Struct(self, struct NIO_Selector, &NIO_Selector_type, selector);

    if (!RB_TYPE_P(selector->selectables, T_HASH)) {
        return Qtrue;
    }

    return RHASH_EMPTY_P(selector->selectables) ? Qtrue : Qfalse;
}

/* Called whenever a timeout fires on the event loop */
static void NIO_Selector_timeout_callback(struct ev_loop *ev_loop, struct ev_timer *timer, int revents)
{
    (void)ev_loop;
    (void)timer;
    (void)revents;
}

/* Called whenever a wakeup request is sent to a selector */
static void NIO_Selector_wakeup_callback(struct ev_loop *ev_loop, struct ev_io *io, int revents)
{
    char buffer[128];
    struct NIO_Selector *selector = (struct NIO_Selector *)io->data;

    (void)ev_loop;
    (void)revents;

    selector->selecting = 0;
    selector->wakeup_fired = 1;

    /* Drain the wakeup pipe, giving us level-triggered behavior */
    for (;;) {
        ssize_t r = read(selector->wakeup_reader, buffer, sizeof(buffer));
        if (r > 0) {
            continue;
        }
        if (r < 0 && errno == EINTR) {
            continue;
        }
        break;
    }

#if defined(__GNUC__) || defined(__clang__)
    __atomic_store_n(&selector->wakeup_pending, 0, __ATOMIC_SEQ_CST);
#endif
}

/* libev callback fired whenever a monitor gets an event */
void NIO_Selector_monitor_callback(struct ev_loop *ev_loop, struct ev_io *io, int revents)
{
    struct NIO_Monitor *monitor_data = (struct NIO_Monitor *)io->data;
    struct NIO_Selector *selector = monitor_data->selector;
    VALUE monitor = monitor_data->self;

    (void)ev_loop;
    assert(monitor_data->interests != 0);

    assert(selector != 0);

    /* The selector was closed by the block while handling another monitor */
    if (selector->closed) {
        return;
    }

    selector->ready_count++;
    monitor_data->revents = revents;

    if (rb_block_given_p()) {
        rb_yield(monitor);
    } else {
        assert(selector->ready_array != Qnil);
        rb_ary_push(selector->ready_array, monitor);
    }
}
