/* The same, through a C++ compiler: the header declares extern "C", and a
 * consumer compiling C++ is the reason that block is there. */

#include "merkmal.h"

int main()
{
    mk_registry *registry = nullptr;
    mk_feature_view view;

    mk_score_options options;

    view.features = nullptr;
    view.count = 0;
    /* The _init functions are defined in the header, so they must compile
     * as C++ too. */
    mk_score_options_init(&options);
    (void)registry;
    (void)view;
    (void)mk_status_string(MK_OK);
    return options.struct_size == sizeof(options) ? 0 : 1;
}
