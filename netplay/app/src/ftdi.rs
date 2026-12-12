//! The SummerCart64's USB chip (an FT232H) over USB itself, for a Mac, whose serial ports can't be trusted
//! with it: FTDI's driver's and Apple's alike stop passing on what the cartridge sends, partway through a
//! burst of it (seconds to a minute into 4 KiB bursts; a three-player game lost its console every minute
//! or two), and nothing but closing the port starts them again. sc64deployer talks to the chip this way too
//! (libftdi), and macOS's drivers leave the chip alone while their ports are closed.
//!
//! The chip's protocol (libftdi's ftdi.c): vendor requests for what a serial port's ioctls do, and the
//! data on two bulk endpoints, each packet from the chip starting with two bytes of modem status.

use crate::sc64::{PID, Port, VID, WRITE_GIVE_UP, io};
use nusb::transfer::{Buffer, Bulk, ControlIn, ControlOut, ControlType, In, Out, Recipient};
use nusb::{Endpoint, Interface, MaybeFuture};
use std::time::{Duration, Instant};

const SIO_RESET: u8 = 0;
const SIO_SET_MODEM_CTRL: u8 = 1;
const SIO_POLL_MODEM_STATUS: u8 = 5;
/// SIO_RESET's values: the chip, what's waiting in it for the cartridge, and what's waiting in it for
/// the computer.
const RESET_CHIP: u16 = 0;
const PURGE_OUTPUT: u16 = 1;
const PURGE_INPUT: u16 = 2;
/// SIO_SET_MODEM_CTRL's values for DTR.
const DTR_HIGH: u16 = 0x0101;
const DTR_LOW: u16 = 0x0100;
/// DSR, in the first byte of the modem status.
const DSR: u8 = 0x20;
/// The requests' index: the chip's first port (an FT232H's only one).
const PORT_A: u16 = 1;
const CONTROL_TIMEOUT: Duration = Duration::from_millis(500);
/// The reads kept waiting on the chip, so what the cartridge sends always has somewhere to go, and the
/// size of each: whole packets.
const READS: usize = 4;
const READ_SIZE: usize = 16 * 512;

pub struct Ftdi {
    interface: Interface,
    input: Endpoint<Bulk, In>,
    output: Endpoint<Bulk, Out>,
}

/// Opens the cartridge's chip, if a cartridge is plugged in.
pub fn open() -> Result<Option<Ftdi>, String> {
    let found = nusb::list_devices().wait().map_err(io)?.find(|d| {
        d.vendor_id() == VID && d.product_id() == PID && (d.product_string() == Some("SC64") || d.serial_number().is_some_and(|s| s.starts_with("SC64")))
    });
    let Some(found) = found else {
        return Ok(None);
    };
    let interface = found.open().wait().and_then(|device| device.claim_interface(0).wait()).map_err(io)?;
    let input = interface.endpoint::<Bulk, In>(0x81).map_err(io)?;
    let output = interface.endpoint::<Bulk, Out>(0x02).map_err(io)?;
    let ftdi = Ftdi { interface, input, output };
    ftdi.request(SIO_RESET, RESET_CHIP)?;
    Ok(Some(ftdi))
}

impl Ftdi {
    fn request(&self, request: u8, value: u16) -> Result<(), String> {
        let request = ControlOut { control_type: ControlType::Vendor, recipient: Recipient::Device, request, value, index: PORT_A, data: &[] };
        self.interface.control_out(request, CONTROL_TIMEOUT).wait().map_err(io)
    }
}

impl Port for Ftdi {
    fn write_reading(&mut self, data: &[u8], incoming: &mut Vec<u8>) -> Result<(), String> {
        self.output.submit(Buffer::from(data));
        let start = Instant::now();
        loop {
            if let Some(written) = self.output.wait_next_complete(Duration::from_millis(1)) {
                return written.status.map_err(io);
            }
            self.read_waiting(incoming)?;
            if start.elapsed() > WRITE_GIVE_UP {
                self.output.cancel_all();
                let written = self.output.wait_next_complete(WRITE_GIVE_UP).map_or(0, |written| written.actual_len);
                return Err(io(format!("wrote {written} of {} bytes", data.len())));
            }
        }
    }

    fn read_waiting(&mut self, incoming: &mut Vec<u8>) -> Result<(), String> {
        while self.input.pending() < READS {
            self.input.submit(Buffer::new(READ_SIZE));
        }
        while let Some(read) = self.input.wait_next_complete(Duration::ZERO) {
            read.status.map_err(io)?;
            for packet in read.buffer.chunks(self.input.max_packet_size()) {
                incoming.extend_from_slice(packet.get(2..).unwrap_or_default()); // after its modem status
            }
            self.input.submit(read.buffer);
        }
        Ok(())
    }

    fn set_dtr(&mut self, level: bool) -> Result<(), String> {
        self.request(SIO_SET_MODEM_CTRL, if level { DTR_HIGH } else { DTR_LOW })
    }

    fn dsr(&mut self) -> Result<bool, String> {
        let request = ControlIn { control_type: ControlType::Vendor, recipient: Recipient::Device, request: SIO_POLL_MODEM_STATUS, value: 0, index: PORT_A, length: 2 };
        let status = self.interface.control_in(request, CONTROL_TIMEOUT).wait().map_err(io)?;
        Ok(status.first().is_some_and(|s| s & DSR != 0))
    }

    fn clear(&mut self) -> Result<(), String> {
        self.request(SIO_RESET, PURGE_OUTPUT)?;
        self.request(SIO_RESET, PURGE_INPUT)?;
        // and what had left the chip already
        std::thread::sleep(Duration::from_millis(2));
        self.read_waiting(&mut vec![])
    }
}
