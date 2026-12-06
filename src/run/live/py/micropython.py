# MicroPython's `micropython` module in live mode: decorators and helpers
# that only matter on the hub do nothing here.

import _live


def const(x):
    return x


def native(f):
    return f


viper = native


def schedule(fn, arg):
    _live.spawn(fn, arg)
    return True


def mem_info(*args):
    pass


def qstr_info(*args):
    pass


def stack_use():
    return 0


def opt_level(*args):
    return 0


def alloc_emergency_exception_buf(n):
    pass


def heap_lock():
    return 0


def heap_unlock():
    return 0


def kbd_intr(c):
    pass
