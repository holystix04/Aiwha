// writes every function of the program to the csv path given as the script argument:
// entry address, body size, name, and the body's address ranges (functions can be split up).
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.AddressRange;
import ghidra.program.model.listing.*;
import java.io.PrintWriter;

public class PcFunctions extends GhidraScript {
    @Override
    public void run() throws Exception {
        try (PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
            out.println("address,size,name,ranges");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (f.isThunk() && f.isExternal())
                    continue;
                StringBuilder ranges = new StringBuilder();
                for (AddressRange r : f.getBody()) {
                    if (ranges.length() > 0)
                        ranges.append(' ');
                    ranges.append(r.getMinAddress()).append('-').append(r.getMaxAddress());
                }
                out.printf("%s,%d,\"%s\",%s%n", f.getEntryPoint(), f.getBody().getNumAddresses(),
                    f.getName(true).replace("\"", "'"), ranges);
            }
        }
    }
}
