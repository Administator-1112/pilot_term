/* term_export.h — symbol visibility for pilot_term internals.
 *
 * Only pilot_module_init may appear in the dynamic symbol table: Pilot loads
 * several modules into the same process, and two modules exporting a helper of
 * the same name would silently bind to each other (RTLD_GLOBAL). Every other
 * function in this module is marked PT_INTERNAL.
 */
#ifndef PILOT_TERM_EXPORT_H
#define PILOT_TERM_EXPORT_H

#define PT_INTERNAL __attribute__((visibility("hidden")))

#endif /* PILOT_TERM_EXPORT_H */
