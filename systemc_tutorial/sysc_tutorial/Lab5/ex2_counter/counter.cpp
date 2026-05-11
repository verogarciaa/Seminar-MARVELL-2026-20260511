#include "counter.h"

void counter::do_count() {
    if (reset.read() == true) {
        value = 0;
    } else if (count.read() == true) {
        value = value + 1;
    }
    q.write(value);
}
