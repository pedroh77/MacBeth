// Classifies and validates missing .text fallback addresses without running full Ghidra
// auto-analysis. For each candidate address, checks whether it is a valid instruction start
// inside the nearest preceding known function (extra entry) or a standalone function.
//
// Args: <symbols_dir> <missing_addrs.txt> <out_json>
//@category BYOG

import java.io.*;
import java.nio.file.*;
import java.util.*;

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;

public class AddFallbackSymbols extends GhidraScript {

    private boolean isPaddingOnly(Function f, Listing listing) {
        int count = 0;
        for (Instruction in : listing.getInstructions(f.getBody(), true)) {
            count++;
            String m = in.getMnemonicString();
            if (!m.equalsIgnoreCase("INT3") && !m.equalsIgnoreCase("INT")
                    && !m.equalsIgnoreCase("HLT") && !m.equalsIgnoreCase("NOP")) {
                return false;
            }
        }
        return count > 0;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) {
            throw new IllegalArgumentException("Expected <symbols_dir> <missing_addrs.txt> <out_json>");
        }
        File symDir = new File(args[0]);
        File missingFile = new File(args[1]);
        File outJson = new File(args[2]);

        Memory mem = currentProgram.getMemory();
        MemoryBlock text = mem.getBlock(".text");
        if (text == null) {
            throw new IllegalStateException("No .text block found in program");
        }
        Listing listing = currentProgram.getListing();
        FunctionManager fm = currentProgram.getFunctionManager();

        // Load existing function entry addresses into a sorted map for fast floor lookup.
        TreeMap<Long, String> knownFns = new TreeMap<>();
        File fTsv = new File(symDir, "functions.tsv");
        if (fTsv.isFile()) {
            try (BufferedReader br = Files.newBufferedReader(fTsv.toPath())) {
                String line = br.readLine(); // header
                while ((line = br.readLine()) != null) {
                    if (line.isEmpty()) continue;
                    String[] parts = line.split("\t", 2);
                    long addr = Long.parseUnsignedLong(parts[0], 16);
                    String name = parts.length > 1 ? parts[1] : String.format("FUN_%08x", addr);
                    knownFns.put(addr, name);
                }
            }
        }

        List<Long> candidates = new ArrayList<>();
        for (String raw : Files.readAllLines(missingFile.toPath())) {
            String s = raw.trim();
            if (s.isEmpty() || s.startsWith("#")) continue;
            candidates.add(Long.decode(s));
        }

        // First disassemble and build only the nearest preceding known functions so we can
        // detect secondary entry points that fall inside an existing function body.
        Set<Long> prevRoots = new LinkedHashSet<>();
        for (long c : candidates) {
            Map.Entry<Long, String> fl = knownFns.floorEntry(c);
            if (fl != null && fl.getKey() < c && (c - fl.getKey()) < 0x100000L) {
                prevRoots.add(fl.getKey());
            }
        }
        if (!prevRoots.isEmpty()) {
            AddressSet seeds = new AddressSet();
            for (long r : prevRoots) seeds.add(toAddr(r));
            new DisassembleCommand(seeds, null, true).applyTo(currentProgram, monitor);
            for (long r : prevRoots) {
                Address a = toAddr(r);
                if (listing.getInstructionAt(a) != null && fm.getFunctionAt(a) == null) {
                    new CreateFunctionCmd(a).applyTo(currentProgram, monitor);
                }
            }
        }

        List<Long> newFunctions = new ArrayList<>();
        TreeMap<Long, List<Long>> newExtras = new TreeMap<>();
        List<String> skipped = new ArrayList<>();

        for (long c : candidates) {
            if (monitor.isCancelled()) break;
            Address a = toAddr(c);
            if (!text.contains(a)) {
                skipped.add(String.format("0x%x: outside .text", c));
                continue;
            }
            if (knownFns.containsKey(c)) {
                skipped.add(String.format("0x%x: already in functions.tsv", c));
                continue;
            }
            if (listing.getInstructionAt(a) == null) {
                if (listing.getInstructionContaining(a) != null) {
                    skipped.add(String.format("0x%x: mid-instruction", c));
                    continue;
                }
                new DisassembleCommand(a, null, true).applyTo(currentProgram, monitor);
                if (listing.getInstructionAt(a) == null) {
                    skipped.add(String.format("0x%x: failed to disassemble", c));
                    continue;
                }
            }

            Function owner = fm.getFunctionContaining(a);
            if (owner != null && knownFns.containsKey(owner.getEntryPoint().getOffset())) {
                long parent = owner.getEntryPoint().getOffset();
                if (parent != c) {
                    newExtras.computeIfAbsent(parent, k -> new ArrayList<>()).add(c);
                    continue;
                }
            }

            Function fn = fm.getFunctionAt(a);
            if (fn == null) {
                new CreateFunctionCmd(a).applyTo(currentProgram, monitor);
                fn = fm.getFunctionAt(a);
            }
            if (fn != null && isPaddingOnly(fn, listing)) {
                skipped.add(String.format("0x%x: padding only", c));
                continue;
            }
            newFunctions.add(c);
            knownFns.put(c, String.format("FUN_%08x", c));
        }

        StringBuilder sb = new StringBuilder();
        sb.append("{\n  \"new_functions\": [");
        for (int i = 0; i < newFunctions.size(); i++) {
            if (i > 0) sb.append(", ");
            sb.append(newFunctions.get(i));
        }
        sb.append("],\n  \"new_extras\": {");
        boolean firstParent = true;
        for (Map.Entry<Long, List<Long>> e : newExtras.entrySet()) {
            if (!firstParent) sb.append(", ");
            firstParent = false;
            sb.append('"').append(e.getKey()).append("\": [");
            List<Long> vals = e.getValue();
            for (int i = 0; i < vals.size(); i++) {
                if (i > 0) sb.append(", ");
                sb.append(vals.get(i));
            }
            sb.append(']');
        }
        sb.append("},\n  \"skipped\": [");
        for (int i = 0; i < skipped.size(); i++) {
            if (i > 0) sb.append(", ");
            sb.append('"').append(skipped.get(i).replace("\"", "\\\"")).append('"');
        }
        sb.append("]\n}\n");

        if (outJson.getParentFile() != null) outJson.getParentFile().mkdirs();
        Files.write(outJson.toPath(), sb.toString().getBytes("UTF-8"));
        println(String.format("AddFallbackSymbols: %d new functions, %d extra parents, %d skipped -> %s",
                newFunctions.size(), newExtras.size(), skipped.size(), outJson));
    }
}
