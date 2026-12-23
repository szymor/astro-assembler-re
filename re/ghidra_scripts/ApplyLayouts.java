// Apply the game state's layouts from src/core/state.h to the database: each
// `typedef struct { ... } name;` there becomes a structure (category
// /AstroAssembler, replacing an older one of the same name), and each line
// "// @place <type> <hex address> [count]" puts it (or an array of it) on the
// data at that address. The structs there are packed (#pragma pack(1)) and use
// only the fixed-width integer types, arrays and the structs defined before.
// Arguments: path of state.h.
// @category AstroAssembler

import ghidra.app.script.GhidraScript;
import ghidra.app.util.cparser.C.CParser;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;

import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class ApplyLayouts extends GhidraScript {
    private static final CategoryPath CATEGORY = new CategoryPath("/AstroAssembler");

    @Override
    protected void run() throws Exception {
        String text = new String(Files.readAllBytes(Paths.get(getScriptArgs()[0])));

        // The struct definitions only, for the C parser (no macros, no asserts).
        StringBuilder defs = new StringBuilder(
            "typedef unsigned char uint8_t; typedef unsigned short uint16_t; typedef unsigned int uint32_t;\n" +
            "typedef signed char int8_t; typedef short int16_t; typedef int int32_t;\n#pragma pack(push, 1)\n");
        List<String> names = new ArrayList<>();
        Matcher m = Pattern.compile("typedef struct \\{.*?\\} (\\w+);", Pattern.DOTALL).matcher(text);
        while (m.find()) {
            defs.append(m.group().replaceAll("/\\*.*?\\*/", "")).append('\n');
            names.add(m.group(1));
        }
        defs.append("#pragma pack(pop)\n");

        DataTypeManager dtm = currentProgram.getDataTypeManager();
        StandAloneDataTypeManager parsed = new StandAloneDataTypeManager("state.h");
        CParser parser = new CParser(parsed, false, null);
        int ptx = parsed.startTransaction("parse");
        try {
            parser.parse(defs.toString());
            for (String name : names) {             // into our category, with what they use
                DataType dt = parser.getTypes().get(name);
                if (dt instanceof TypeDef) dt = ((TypeDef) dt).getBaseDataType();
                if (dt == null) dt = parser.getComposites().get(name);
                if (dt != null) { dt.setNameAndCategory(CATEGORY, name); }
            }
        } finally {
            parsed.endTransaction(ptx, true);
        }

        int tx = dtm.startTransaction("Apply layouts");
        try {
            for (String name : names) {
                DataType dt = parser.getTypes().get(name);
                if (dt == null) dt = parser.getComposites().get(name);
                if (dt == null) { printerr("not parsed: " + name); continue; }
                if (dt instanceof TypeDef) dt = ((TypeDef) dt).getBaseDataType();
                DataType copy = dtm.resolve(dt, DataTypeConflictHandler.REPLACE_HANDLER);
                println("structure " + name + ": " + copy.getLength() + " bytes");
            }
            Matcher p = Pattern.compile("@place (\\w+) ([0-9a-fA-F]+)(?: (\\d+))?").matcher(text);
            while (p.find()) {
                DataType dt = dtm.getDataType(CATEGORY, p.group(1));
                if (dt == null) { printerr("no structure " + p.group(1)); continue; }
                int count = p.group(3) != null ? Integer.parseInt(p.group(3)) : 1;
                if (count > 1) dt = new ArrayDataType(dt, count, dt.getLength(), dtm);
                Address a = toAddr(Long.parseLong(p.group(2), 16));
                clearListing(a, a.add(dt.getLength() - 1));
                createData(a, dt);
                println("placed " + p.group(1) + (count > 1 ? "[" + count + "]" : "") + " at " + a);
            }
        } finally {
            dtm.endTransaction(tx, true);
        }
    }
}
