// SPDX-License-Identifier: Apache-2.0
//! How large one dig is in Svet's own log, for comparison with the 16 bytes repeat_test.c uses.
use svet_world::{EditOp, Fixed3, Mode, OpLog};

#[test]
fn bytes_per_dig() {
    let size = |digs: u32| {
        let mut log = OpLog::new();
        for i in 0..digs {
            log.push(u64::from(i), EditOp::sphere(Fixed3([i64::from(i), 0, 0]), 2560, Mode::Carve));
        }
        log.encode().len()
    };
    println!("svet log bytes per dig: {}", (size(10_000) - size(0)) as f64 / 10_000.0);
    assert_eq!(size(10_000) - size(0), 10_000 * (size(1) - size(0)));
}
