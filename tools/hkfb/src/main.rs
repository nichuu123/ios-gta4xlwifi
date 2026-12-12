// hkfb: the few fastboot commands the loader's own USB path needs, so the ESP can be written without recovery.
//
//   hkfb ramdisk IMAGE  "oem ramdisk" then the image, then "oem run": the payload starts again with
//                       this root image in its resident area, with no flash and no recovery
//   hkfb esp IMAGE      "oem esp" then the image: the loader writes it to the start of userdata
//   hkfb cmd COMMAND    one command, its answer printed
//
// The loader (xnuloader/fastboot.c) takes "oem esp" as "the next download is an ESP image for userdata; it is
// written when the transfer is whole". A download is "download:<size in 8 hex digits>", the answer "DATA<size>",
// then the bytes, then "OKAY" or "FAIL...".
use std::env;
use std::fs;
use std::process::ExitCode;
use std::time::Duration;

use rusb::{Context, DeviceHandle, Direction, TransferType, UsbContext};

const VENDOR: u16 = 0x18d1;
const PRODUCT: u16 = 0xd00d;

struct Fb {
	handle: DeviceHandle<Context>,
	ep_in: u8,
	ep_out: u8,
}

impl Fb {
	fn open() -> Result<Self, String> {
		let context = Context::new().map_err(|e| format!("no libusb: {e}"))?;
		for device in context.devices().map_err(|e| format!("no devices: {e}"))?.iter() {
			let descriptor = match device.device_descriptor() {
				Ok(descriptor) => descriptor,
				Err(_) => continue,
			};
			if descriptor.vendor_id() != VENDOR || descriptor.product_id() != PRODUCT {
				continue;
			}
			let handle = device.open().map_err(|e| format!("cannot open the loader: {e}"))?;
			let config = device.active_config_descriptor().map_err(|e| format!("no configuration: {e}"))?;
			let mut ep_in = 0;
			let mut ep_out = 0;
			let mut number = 0;
			for interface in config.interfaces() {
				for setting in interface.descriptors() {
					for endpoint in setting.endpoint_descriptors() {
						if endpoint.transfer_type() != TransferType::Bulk {
							continue;
						}
						if endpoint.direction() == Direction::In && ep_in == 0 {
							ep_in = endpoint.address();
						} else if endpoint.direction() == Direction::Out && ep_out == 0 {
							ep_out = endpoint.address();
						}
					}
					if ep_in != 0 && ep_out != 0 {
						number = setting.interface_number();
						break;
					}
				}
				if ep_in != 0 && ep_out != 0 {
					break;
				}
			}
			if ep_in == 0 || ep_out == 0 {
				return Err("the loader has no bulk pair".to_string());
			}
			let _ = handle.set_auto_detach_kernel_driver(true);
			handle.claim_interface(number).map_err(|e| format!("claim interface {number}: {e}"))?;
			return Ok(Self { handle, ep_in, ep_out });
		}
		Err(format!("no loader at {VENDOR:04x}:{PRODUCT:04x}"))
	}

	fn read(&mut self, buf: &mut [u8], timeout: Duration) -> Result<usize, String> {
		match self.handle.read_bulk(self.ep_in, buf, timeout) {
			Ok(n) => Ok(n),
			Err(rusb::Error::Timeout) => Err("the read timed out".to_string()),
			Err(e) => Err(format!("read: {e}")),
		}
	}

	fn write(&mut self, data: &[u8], timeout: Duration) -> Result<(), String> {
		match self.handle.write_bulk(self.ep_out, data, timeout) {
			Ok(_) => Ok(()),
			Err(e) => {
				/* a transfer stopped mid-way leaves the endpoint halted: clear it and try the same write once */
				let _ = self.handle.clear_halt(self.ep_out);
				println!("  ({e}; the endpoint was cleared, writing again)");
				self.handle
					.write_bulk(self.ep_out, data, timeout)
					.map(|_| ())
					.map_err(|e| format!("write: {e}"))
			}
		}
	}

	/// one answer: OKAY is final, FAIL is an error, INFO is printed and the read goes on
	fn reply(&mut self) -> Result<(), String> {
		let mut line = Vec::new();
		loop {
			let mut buf = [0u8; 256];
			let n = self.read(&mut buf, Duration::from_secs(60))?;
			line.extend_from_slice(&buf[..n]);
			let text = String::from_utf8_lossy(&line).to_string();
			if text.len() >= 4 {
				if text.starts_with("OKAY") {
					println!("OKAY");
					return Ok(());
				}
				if text.starts_with("FAIL") {
					return Err(format!("the loader said: {text}"));
				}
			}
		}
	}

	fn command(&mut self, command: &str) -> Result<(), String> {
		println!("> {command}");
		self.write(command.as_bytes(), Duration::from_secs(5))?;
		self.reply()
	}

	fn download(&mut self, data: &[u8]) -> Result<(), String> {
		println!("> download:{:08x} ({} bytes)", data.len(), data.len());
		self.write(format!("download:{:08x}", data.len()).as_bytes(), Duration::from_secs(5))?;
		let mut buf = [0u8; 64];
		let n = self.read(&mut buf, Duration::from_secs(10))?;
		let answer = String::from_utf8_lossy(&buf[..n]).to_string();
		if !answer.starts_with("DATA") {
			return Err(format!("no DATA to the download: {answer}"));
		}
		let step = 1 << 20;
		let mut sent = 0usize;
		for chunk in data.chunks(step) {
			self.write(chunk, Duration::from_secs(60))?;
			sent += chunk.len();
			if sent % (16 << 20) < step {
				println!("  {sent} of {} bytes", data.len());
			}
		}
		self.reply()
	}
}

fn main() -> ExitCode {
	let args: Vec<String> = env::args().skip(1).collect();
	let mut fb = match Fb::open() {
		Ok(fb) => fb,
		Err(e) => {
			eprintln!("hkfb: {e}");
			return ExitCode::FAILURE;
		}
	};
	let result = match args.as_slice() {
		[what, rest @ ..] if what == "esp" => match rest {
			[image] => {
				let mut data = match fs::read(image) {
					Ok(data) => data,
					Err(e) => {
						eprintln!("hkfb: {image}: {e}");
						return ExitCode::FAILURE;
					}
				};
				while data.len() % 4096 != 0 {
					data.push(0);
				}
				let ok = fb.command("oem esp").and_then(|_| fb.download(&data));
				if ok.is_ok() {
					println!("the loader wrote the image to userdata");
				}
				ok
			}
			_ => Err("usage: hkfb esp IMAGE".to_string()),
		},
		[what, rest @ ..] if what == "ramdisk" => match rest {
			// "ramdisk IMAGE [run]": hand the loader a root image for its resident area, and (unless
			// "norun") start the payload again with it. No flash and no recovery: iteration on the
			// ramdisk alone is a 4 MB transfer over the cable.
			[image, ..] => {
				let data = match fs::read(image) {
					Ok(data) => data,
					Err(e) => {
						eprintln!("hkfb: {image}: {e}");
						return ExitCode::FAILURE;
					}
				};
				let run = !rest.contains(&"norun".to_string());
				let mut ok = fb.command("oem ramdisk").and_then(|_| fb.download(&data));
				if ok.is_ok() {
					println!("the loader holds the ramdisk ({} bytes)", data.len());
					if run {
						ok = fb.command("oem run");
						if ok.is_ok() {
							println!("the payload is running with the new ramdisk");
						}
					}
				}
				ok
			}
			_ => Err("usage: hkfb ramdisk IMAGE [norun]".to_string()),
		},
		[what, rest @ ..] if what == "cmd" => fb.command(&rest.join(" ")),
		_ => Err("usage: hkfb esp IMAGE | hkfb cmd COMMAND".to_string()),
	};
	match result {
		Ok(()) => ExitCode::SUCCESS,
		Err(e) => {
			eprintln!("hkfb: {e}");
			ExitCode::FAILURE
		}
	}
}
