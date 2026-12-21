//! Runs the 8-bit Git-bus CPU and commits changed chip images in batches.
use std::env;
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::{Command, Stdio};

const DIRTY_CPU: u8 = 0x01;
const DIRTY_RAM: u8 = 0x02;
const DIRTY_VRAM: u8 = 0x04;
const DIRTY_IO: u8 = 0x08;

unsafe extern "C" {
    fn cpu_step(
        cpu: *mut u8,
        ram: *mut u8,
        vram: *mut u8,
        io: *mut u8,
        trace_out: *mut i8,
        trace_cap: u32,
    ) -> u8;
}


// Keeps the repository location and branch together so every Git command
// targets the same hardware bus.
struct GitBus {
    repo_dir: String,
    branch: String,
}

impl GitBus {
    fn new(repo_dir: &str, branch: &str) -> Self {
        Self {
            repo_dir: repo_dir.to_string(),
            branch: branch.to_string(),
        }
    }

    // Run Git directly (without a shell); optional stdin carries binary chip data.
    fn git(&self, args: &[&str], stdin_bytes: Option<&[u8]>, extra_env: Option<(&str, &str)>) -> Result<Vec<u8>, String> {
        let mut cmd = Command::new("git");
        cmd.args(args)
            .current_dir(&self.repo_dir)
            .stdout(Stdio::piped())
            .stderr(Stdio::piped());

        if stdin_bytes.is_some() {
            cmd.stdin(Stdio::piped());
        }
        if let Some((k, v)) = extra_env {
            cmd.env(k, v);
        }

        let mut child = cmd.spawn().map_err(|e| format!("Failed to spawn git: {e}"))?;
        if let Some(data) = stdin_bytes {
            child.stdin.take().unwrap().write_all(data).map_err(|e| e.to_string())?;
        }

        let out = child.wait_with_output().map_err(|e| e.to_string())?;
        if !out.status.success() {
            return Err(String::from_utf8_lossy(&out.stderr).trim().to_string());
        }
        Ok(out.stdout)
    }

    fn fetch(&self) -> Result<(), String> {
        self.git(&["fetch", "origin", &self.branch], None, None)?;
        Ok(())
    }

    fn read_chip(&self, name: &str, expected_len: usize) -> Result<Vec<u8>, String> {
        // Hardware images have fixed sizes; missing tail bytes represent zeroes.
        let spec = format!("origin/{}:{}", self.branch, name);
        let mut data = self.git(&["show", &spec], None, None)?;
        data.resize(expected_len, 0);
        Ok(data)
    }

    fn commit_chips(&self, updates: &[(&str, &[u8])], message: &str) -> Result<String, String> {
        // Retry each push from a freshly fetched parent if another device wins a race.
        for attempt in 0..4 {
            self.fetch()?;
            let remote_ref = format!("origin/{}", self.branch);
            let parent = String::from_utf8(self.git(&["rev-parse", &remote_ref], None, None)?)
                .map_err(|e| e.to_string())?
                .trim()
                .to_string();

            let tmp_idx = env::temp_dir().join(format!("git_bus_idx_{}_{}", std::process::id(), attempt));
            let _ = fs::remove_file(&tmp_idx);
            let idx_str = tmp_idx.to_str().unwrap();

            let tree_sha = (|| -> Result<String, String> {
                // Build a tree with only these chip paths changed; the worktree stays untouched.
                self.git(&["read-tree", &parent], None, Some(("GIT_INDEX_FILE", idx_str)))?;
                for (filename, bytes) in updates {
                    let blob_sha = String::from_utf8(
                        self.git(&["hash-object", "-w", "--stdin"], Some(bytes), None)?,
                    )
                    .map_err(|e| e.to_string())?
                    .trim()
                    .to_string();

                    let cacheinfo = format!("100644,{},{}", blob_sha, filename);
                    self.git(
                        &["update-index", "--add", "--cacheinfo", &cacheinfo],
                        None,
                        Some(("GIT_INDEX_FILE", idx_str)),
                    )?;
                }
                let tree = String::from_utf8(
                    self.git(&["write-tree"], None, Some(("GIT_INDEX_FILE", idx_str)))?,
                )
                .map_err(|e| e.to_string())?
                .trim()
                .to_string();
                Ok(tree)
            })();

            let _ = fs::remove_file(&tmp_idx);
            let tree_sha = tree_sha?;

            let commit_sha = String::from_utf8(
                self.git(&["commit-tree", &tree_sha, "-p", &parent, "-m", message], None, None)?,
            )
            .map_err(|e| e.to_string())?
            .trim()
            .to_string();

            let refspec = format!("{}:refs/heads/{}", commit_sha, self.branch);
            if self.git(&["push", "origin", &refspec], None, None).is_ok() {
                return Ok(commit_sha);
            }
        }
        Err("Failed to push after retries".to_string())
    }
}

fn batch_cycles() -> Result<usize, String> {
    let mut args = env::args().skip(1);
    let mut batch = 64usize;

    while let Some(arg) = args.next() {
        if arg == "--batch-cycles" {
            let value = args
                .next()
                .ok_or_else(|| "--batch-cycles requires a positive integer".to_string())?;
            batch = value
                .parse::<usize>()
                .map_err(|_| "--batch-cycles requires a positive integer".to_string())?;
            if batch == 0 {
                return Err("--batch-cycles must be at least 1".to_string());
            }
        } else {
            return Err(format!("Unknown argument: {arg}"));
        }
    }

    Ok(batch)
}

fn render_vram_ascii(vram: &[u8]) {
    println!("\n┌────────────────────────────────────────────────────────────────┐");
    for y in 0..32 {
        print!("│");
        for x in 0..64 {
            let byte_idx = (y * 8) + (x / 8);
            let mask = 0x80 >> (x % 8);
            if (vram[byte_idx] & mask) != 0 {
                print!("█");
            } else {
                print!(" ");
            }
        }
        println!("│");
    }
    println!("└────────────────────────────────────────────────────────────────┘");
}

fn main() -> Result<(), String> {
    let repo_dir = if Path::new("SPEC.md").exists() { "." } else { ".." };
    let bus = GitBus::new(repo_dir, "hw-bus");
    let batch_limit = batch_cycles()?;

    println!(
        "Connecting to Git motherboard (origin/hw-bus), committing every {batch_limit} instruction(s)..."
    );
    bus.fetch()?;
    let mut cpu = bus.read_chip("cpu.bin", 16)?;
    let mut ram = bus.read_chip("ram.bin", 4096)?;
    let mut vram = bus.read_chip("vram.bin", 256)?;

    loop {
        // Poll external devices once per batch rather than authenticating on every CPU cycle.
        bus.fetch()?;
        let mut io = bus.read_chip("io.bin", 16)?;

        // DMA runs outside the CPU process; wait for its status, then reload RAM.
        if io[0x06] == 0x02 {
            println!("DMA transfer complete! Reloading ram.bin from Git bus...");
            ram = bus.read_chip("ram.bin", 4096)?;
            io[0x06] = 0x00;
            bus.commit_chips(&[("io.bin", &io)], "[CPU  #DMA ] ACK DMA_DONE -> io.bin")?;
        } else if io[0x06] == 0x01 {
            // Waiting on Go DMA controller to finish sector transfer
            std::thread::sleep(std::time::Duration::from_millis(1500));
            continue;
        }

        if cpu[0x05] != 0x00 {
            println!("CPU halted (status=0x{:02X}).", cpu[0x05]);
            break;
        }

        let mut dirty_batch = 0;
        let mut traces = Vec::new();
        let mut changed_names: Vec<&str> = Vec::new();
        let first_cycle = u16::from_le_bytes([cpu[0x0E], cpu[0x0F]]);

        for _ in 0..batch_limit {
            if cpu[0x05] != 0x00 {
                break;
            }

            let mut trace_buf = [0i8; 128];
            let dirty = unsafe {
                // The C core edits these buffers and returns bits for changed chips.
                cpu_step(
                    cpu.as_mut_ptr(),
                    ram.as_mut_ptr(),
                    vram.as_mut_ptr(),
                    io.as_mut_ptr(),
                    trace_buf.as_mut_ptr(),
                    trace_buf.len() as u32,
                )
            };
            dirty_batch |= dirty;

            let trace = unsafe { std::ffi::CStr::from_ptr(trace_buf.as_ptr()) }
                .to_string_lossy()
                .to_string();
            traces.push(trace);

            if dirty & DIRTY_RAM != 0 && !changed_names.contains(&"ram.bin") {
                changed_names.push("ram.bin");
            }
            if dirty & DIRTY_VRAM != 0 && !changed_names.contains(&"vram.bin") {
                changed_names.push("vram.bin");
            }
            if dirty & DIRTY_IO != 0 && !changed_names.contains(&"io.bin") {
                changed_names.push("io.bin");
            }

            // DMA needs the external disk controller to observe the request before execution continues.
            if io[0x06] == 0x01 || cpu[0x05] == 0xFF {
                break;
            }
        }

        // No chip changed, so there is nothing to commit to Git this batch.
        if dirty_batch == 0 {
            continue;
        }

        let cycles = u16::from_le_bytes([cpu[0x0E], cpu[0x0F]]);
        let completed = cycles.wrapping_sub(first_cycle);
        let mut updates: Vec<(&str, &[u8])> = Vec::new();

        if (dirty_batch & DIRTY_CPU) != 0 {
            updates.push(("cpu.bin", &cpu));
            changed_names.push("cpu.bin");
        }
        if (dirty_batch & DIRTY_RAM) != 0 {
            updates.push(("ram.bin", &ram));
        }
        if (dirty_batch & DIRTY_VRAM) != 0 {
            updates.push(("vram.bin", &vram));
        }
        if (dirty_batch & DIRTY_IO) != 0 {
            updates.push(("io.bin", &io));
        }

        let msg = format!(
            "[CPU  #{:04}] BATCH {} instruction(s): {} -> {}",
            cycles,
            completed,
            traces.join(" | "),
            changed_names.join(", ")
        );
        let sha = bus.commit_chips(&updates, &msg)?;
        println!("{} [{}]", msg, &sha[..7]);
    }

    render_vram_ascii(&vram);
    Ok(())
}
