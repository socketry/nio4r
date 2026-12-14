/*
 * Copyright (c) 2011 Tony Arcieri. Distributed under the MIT License. See
 * LICENSE.txt for further details.
 */

#include "nio4r.h"
#include <assert.h>

static VALUE mNIO = Qnil;
static VALUE cNIO_Monitor = Qnil;

static VALUE sym_r = Qnil;
static VALUE sym_w = Qnil;
static VALUE sym_rw = Qnil;

static ID id_deregister;
static ID id_inspect;

/* Allocator/deallocator */
static VALUE NIO_Monitor_allocate(VALUE klass);
static void NIO_Monitor_mark(void *data);
#ifdef HAVE_RB_GC_MARK_MOVABLE
static void NIO_Monitor_compact(void *data);
#endif
static size_t NIO_Monitor_memsize(const void *data);

/* Methods */
static VALUE NIO_Monitor_initialize(VALUE self, VALUE io, VALUE interests, VALUE selector_obj);
static VALUE NIO_Monitor_close(int argc, VALUE *argv, VALUE self);
static VALUE NIO_Monitor_is_closed(VALUE self);
static VALUE NIO_Monitor_io(VALUE self);
static VALUE NIO_Monitor_interests(VALUE self);
static VALUE NIO_Monitor_set_interests(VALUE self, VALUE interests);
static VALUE NIO_Monitor_add_interest(VALUE self, VALUE interest);
static VALUE NIO_Monitor_remove_interest(VALUE self, VALUE interest);
static VALUE NIO_Monitor_selector(VALUE self);
static VALUE NIO_Monitor_is_readable(VALUE self);
static VALUE NIO_Monitor_is_writable(VALUE self);
static VALUE NIO_Monitor_value(VALUE self);
static VALUE NIO_Monitor_set_value(VALUE self, VALUE obj);
static VALUE NIO_Monitor_readiness(VALUE self);

/* Internal C functions */
static void NIO_Monitor_setup(VALUE self, struct NIO_Monitor *monitor, VALUE io, VALUE interests, VALUE selector_obj, struct NIO_Selector *selector);
static int NIO_Monitor_symbol2interest(VALUE interests);
static void NIO_Monitor_update_interests(VALUE self, int interests);

/* Compatibility for Ruby <= 3.1 */
#ifndef HAVE_RB_IO_DESCRIPTOR
static int
io_descriptor_fallback(VALUE io)
{
    rb_io_t *fptr;
    GetOpenFile(io, fptr);
    return fptr->fd;
}
#define rb_io_descriptor io_descriptor_fallback
#endif

/* Monitor control how a channel is being waited for by a monitor */
void Init_NIO_Monitor(void)
{
    mNIO = rb_define_module("NIO");
    cNIO_Monitor = rb_define_class_under(mNIO, "Monitor", rb_cObject);
    rb_define_alloc_func(cNIO_Monitor, NIO_Monitor_allocate);

    rb_define_method(cNIO_Monitor, "initialize", NIO_Monitor_initialize, 3);
    rb_define_method(cNIO_Monitor, "close", NIO_Monitor_close, -1);
    rb_define_method(cNIO_Monitor, "closed?", NIO_Monitor_is_closed, 0);
    rb_define_method(cNIO_Monitor, "io", NIO_Monitor_io, 0);
    rb_define_method(cNIO_Monitor, "interests", NIO_Monitor_interests, 0);
    rb_define_method(cNIO_Monitor, "interests=", NIO_Monitor_set_interests, 1);
    rb_define_method(cNIO_Monitor, "add_interest", NIO_Monitor_add_interest, 1);
    rb_define_method(cNIO_Monitor, "remove_interest", NIO_Monitor_remove_interest, 1);
    rb_define_method(cNIO_Monitor, "selector", NIO_Monitor_selector, 0);
    rb_define_method(cNIO_Monitor, "value", NIO_Monitor_value, 0);
    rb_define_method(cNIO_Monitor, "value=", NIO_Monitor_set_value, 1);
    rb_define_method(cNIO_Monitor, "readiness", NIO_Monitor_readiness, 0);
    rb_define_method(cNIO_Monitor, "readable?", NIO_Monitor_is_readable, 0);
    rb_define_method(cNIO_Monitor, "writable?", NIO_Monitor_is_writable, 0);
    rb_define_method(cNIO_Monitor, "writeable?", NIO_Monitor_is_writable, 0);

    sym_r = ID2SYM(rb_intern("r"));
    sym_w = ID2SYM(rb_intern("w"));
    sym_rw = ID2SYM(rb_intern("rw"));

    id_deregister = rb_intern("deregister");
    id_inspect = rb_intern("inspect");
}

static const rb_data_type_t NIO_Monitor_type = {
    .wrap_struct_name = "NIO::Monitor",
    .function = {
        .dmark = NIO_Monitor_mark,
        .dfree = RUBY_TYPED_DEFAULT_FREE,
        .dsize = NIO_Monitor_memsize,
#ifdef HAVE_RB_GC_MARK_MOVABLE
        .dcompact = NIO_Monitor_compact,
#endif
    },
    .flags = RUBY_TYPED_FREE_IMMEDIATELY | RUBY_TYPED_WB_PROTECTED
};

static VALUE NIO_Monitor_allocate(VALUE klass)
{
    struct NIO_Monitor *monitor;
    VALUE obj = TypedData_Make_Struct(klass, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    RB_OBJ_WRITE(obj, &monitor->self, Qnil);
    RB_OBJ_WRITE(obj, &monitor->io, Qnil);
    RB_OBJ_WRITE(obj, &monitor->interests_sym, Qnil);
    RB_OBJ_WRITE(obj, &monitor->selector_obj, Qnil);
    RB_OBJ_WRITE(obj, &monitor->value, Qnil);

    return obj;
}

static void NIO_Monitor_mark(void *data)
{
    struct NIO_Monitor *monitor = (struct NIO_Monitor *)data;
    rb_gc_mark_movable(monitor->self);
    rb_gc_mark_movable(monitor->io);
    rb_gc_mark_movable(monitor->interests_sym);
    rb_gc_mark_movable(monitor->selector_obj);
    rb_gc_mark_movable(monitor->value);
}

#ifdef HAVE_RB_GC_MARK_MOVABLE
static void NIO_Monitor_compact(void *data)
{
    struct NIO_Monitor *monitor = (struct NIO_Monitor *)data;
    monitor->self = rb_gc_location(monitor->self);
    monitor->io = rb_gc_location(monitor->io);
    monitor->interests_sym = rb_gc_location(monitor->interests_sym);
    monitor->selector_obj = rb_gc_location(monitor->selector_obj);
    monitor->value = rb_gc_location(monitor->value);
}
#endif

static size_t NIO_Monitor_memsize(const void *data)
{
    const struct NIO_Monitor *monitor = (const struct NIO_Monitor *)data;
    return sizeof(*monitor);
}

static void NIO_Monitor_setup(VALUE self, struct NIO_Monitor *monitor, VALUE io, VALUE interests, VALUE selector_obj, struct NIO_Selector *selector)
{
    int ev_interests;
    VALUE io_obj;
    int descriptor;

    if (monitor->selector) {
        rb_raise(rb_eRuntimeError, "monitor is already initialized");
    }

    if (interests == sym_r) {
        ev_interests = EV_READ;
    } else if (interests == sym_w) {
        ev_interests = EV_WRITE;
    } else if (interests == sym_rw) {
        ev_interests = EV_READ | EV_WRITE;
    } else {
        Check_Type(interests, T_SYMBOL);
        rb_raise(rb_eArgError, "invalid event type %s (must be :r, :w, or :rw)", RSTRING_PTR(rb_funcall(interests, id_inspect, 0)));
    }

    io_obj = RB_TYPE_P(io, T_FILE) ? io : rb_convert_type(io, T_FILE, "IO", "to_io");
    descriptor = rb_io_descriptor(io_obj);

    if (!selector) {
        selector = NIO_Selector_unwrap(selector_obj);
    }

    if (selector->closed || !selector->ev_loop) {
        rb_raise(rb_eIOError, "selector is closed");
    }

    monitor->interests = ev_interests;
    ev_io_init(&monitor->ev_io, NIO_Selector_monitor_callback, descriptor, monitor->interests);

    RB_OBJ_WRITE(self, &monitor->self, self);
    RB_OBJ_WRITE(self, &monitor->io, io);
    RB_OBJ_WRITE(self, &monitor->interests_sym, interests);
    RB_OBJ_WRITE(self, &monitor->selector_obj, selector_obj);

    monitor->ev_io.data = (void *)monitor;

    /* We can safely hang onto this as we also hang onto a reference to the
       object where it originally came from */
    monitor->selector = selector;

    if (monitor->interests) {
        ev_io_start(selector->ev_loop, &monitor->ev_io);
    }
}

VALUE NIO_Monitor_new_internal(VALUE io, VALUE interests, VALUE selector_obj, struct NIO_Selector *selector)
{
    struct NIO_Monitor *monitor;
    VALUE self = TypedData_Make_Struct(cNIO_Monitor, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    RB_OBJ_WRITE(self, &monitor->self, Qnil);
    RB_OBJ_WRITE(self, &monitor->io, Qnil);
    RB_OBJ_WRITE(self, &monitor->interests_sym, Qnil);
    RB_OBJ_WRITE(self, &monitor->selector_obj, Qnil);
    RB_OBJ_WRITE(self, &monitor->value, Qnil);

    NIO_Monitor_setup(self, monitor, io, interests, selector_obj, selector);
    return self;
}

static VALUE NIO_Monitor_initialize(VALUE self, VALUE io, VALUE interests, VALUE selector_obj)
{
    struct NIO_Monitor *monitor;

    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);
    NIO_Monitor_setup(self, monitor, io, interests, selector_obj, NULL);

    return Qnil;
}

void NIO_Monitor_close_internal(VALUE self, int deregister)
{
    VALUE selector_obj;
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    selector_obj = monitor->selector_obj;

    if (selector_obj != Qnil) {
        /* if ev_loop is 0, it means that the loop has been stopped already (see NIO_Selector_shutdown) */
        if (monitor->interests && monitor->selector->ev_loop) {
            ev_io_stop(monitor->selector->ev_loop, &monitor->ev_io);
        }

        monitor->selector = 0;
        RB_OBJ_WRITE(self, &monitor->selector_obj, Qnil);

        if (deregister) {
            rb_funcall(selector_obj, id_deregister, 1, monitor->io);
        }
    }
}

static VALUE NIO_Monitor_close(int argc, VALUE *argv, VALUE self)
{
    VALUE deregister;

    rb_scan_args(argc, argv, "01", &deregister);
    /* Default value is true */
    NIO_Monitor_close_internal(self, deregister == Qtrue || deregister == Qnil);

    return Qnil;
}

static VALUE NIO_Monitor_is_closed(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    return monitor->selector == 0 ? Qtrue : Qfalse;
}

static VALUE NIO_Monitor_io(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    return monitor->io;
}

static VALUE NIO_Monitor_interests(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    return monitor->interests_sym;
}

static VALUE NIO_Monitor_set_interests(VALUE self, VALUE interests)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    if (NIL_P(interests)) {
        NIO_Monitor_update_interests(self, 0);
    } else {
        NIO_Monitor_update_interests(self, NIO_Monitor_symbol2interest(interests));
    }

    return monitor->interests_sym;
}

static VALUE NIO_Monitor_add_interest(VALUE self, VALUE interest)
{
    struct NIO_Monitor *monitor;
    int new_interests;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    new_interests = monitor->interests | NIO_Monitor_symbol2interest(interest);
    NIO_Monitor_update_interests(self, new_interests);

    return monitor->interests_sym;
}

static VALUE NIO_Monitor_remove_interest(VALUE self, VALUE interest)
{
    struct NIO_Monitor *monitor;
    int new_interests;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    new_interests = monitor->interests & ~NIO_Monitor_symbol2interest(interest);
    NIO_Monitor_update_interests(self, new_interests);

    return monitor->interests_sym;
}

static VALUE NIO_Monitor_selector(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    return monitor->selector_obj;
}

static VALUE NIO_Monitor_value(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    return monitor->value;
}

static VALUE NIO_Monitor_set_value(VALUE self, VALUE obj)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    RB_OBJ_WRITE(self, &monitor->value, obj);
    return obj;
}

static VALUE NIO_Monitor_readiness(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    if ((monitor->revents & (EV_READ | EV_WRITE)) == (EV_READ | EV_WRITE)) {
        return sym_rw;
    } else if (monitor->revents & EV_READ) {
        return sym_r;
    } else if (monitor->revents & EV_WRITE) {
        return sym_w;
    } else {
        return Qnil;
    }
}

static VALUE NIO_Monitor_is_readable(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    if (monitor->revents & EV_READ) {
        return Qtrue;
    } else {
        return Qfalse;
    }
}

static VALUE NIO_Monitor_is_writable(VALUE self)
{
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    if (monitor->revents & EV_WRITE) {
        return Qtrue;
    } else {
        return Qfalse;
    }
}

/* Internal C functions */

static int NIO_Monitor_symbol2interest(VALUE interests)
{
    if (interests == sym_r) {
        return EV_READ;
    } else if (interests == sym_w) {
        return EV_WRITE;
    } else if (interests == sym_rw) {
        return EV_READ | EV_WRITE;
    } else {
        Check_Type(interests, T_SYMBOL);
        rb_raise(rb_eArgError, "invalid interest type %s (must be :r, :w, or :rw)", RSTRING_PTR(rb_funcall(interests, id_inspect, 0)));
    }
}

static void NIO_Monitor_update_interests(VALUE self, int interests)
{
    VALUE interests_sym;
    struct NIO_Monitor *monitor;
    TypedData_Get_Struct(self, struct NIO_Monitor, &NIO_Monitor_type, monitor);

    if (monitor->selector == 0) {
        rb_raise(rb_eEOFError, "monitor is closed");
    }

    if (interests) {
        switch (interests) {
            case EV_READ:
                interests_sym = sym_r;
                break;
            case EV_WRITE:
                interests_sym = sym_w;
                break;
            case EV_READ | EV_WRITE:
                interests_sym = sym_rw;
                break;
            default:
                rb_raise(rb_eRuntimeError, "bogus NIO_Monitor_update_interests! (%d)", interests);
        }

        RB_OBJ_WRITE(self, &monitor->interests_sym, interests_sym);
    } else {
        RB_OBJ_WRITE(self, &monitor->interests_sym, Qnil);
    }

    if (monitor->interests != interests) {
        // If the monitor currently has interests, we should stop it.
        if (monitor->interests) {
            ev_io_stop(monitor->selector->ev_loop, &monitor->ev_io);
        }

        // Assign the interests we are now monitoring for:
        monitor->interests = interests;
        ev_io_set(&monitor->ev_io, monitor->ev_io.fd, monitor->interests);

        // If we are interested in events, schedule the monitor back into the event loop:
        if (monitor->interests) {
            ev_io_start(monitor->selector->ev_loop, &monitor->ev_io);
        }
    }
}
