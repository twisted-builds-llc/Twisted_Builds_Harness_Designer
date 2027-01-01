// SPDX-License-Identifier: GPL-3.0-or-later
#include "bom/SharedCopy.h"

#include "bom/Bom.h"
#include "bom/Cost.h"
#include "model/Library.h"

namespace tbh::bom {

std::vector<PartPrice> usedPrices(const Harness &harness, const Library &library)
{
    Library used;
    for (const CostLine &line : costSheet(buildBom(harness, library), library).lines)
        if (const PartPrice *price = library.price(line.kind, line.key))
            used.setPrice(*price);
    return used.prices;
}

Harness sharedCopy(Harness h, const Library &library, const SharedCopyOptions &options)
{
    h.library = usedLibraryEntries(h, library);
    if (options.prices)
        h.library.prices = usedPrices(h, library);
    if (!options.notes) {
        std::erase_if(h.notes, [](const Note &n) { return !n.frameSize; });
        for (Connector &c : h.connectors) {
            c.notes.clear();
            for (Pin &p : c.pins)
                p.notes.clear();
        }
        for (Cable &c : h.cables)
            c.notes.clear();
        for (LayoutAccessory &a : h.accessories)
            a.notes.clear();
        for (BomExtra &e : h.bomExtras)
            e.notes.clear();
    }
    if (!options.author) {
        h.info.author.clear();
        h.info.revisions.clear();
    }
    if (!options.tools) {
        for (PinPart &p : h.library.pinParts)
            p.tools = {};
        for (SplicePart &p : h.library.spliceParts)
            p.crimper.clear();
    }
    if (!options.pictures) {
        for (Connector &c : h.connectors)
            c.picture.clear();
        for (ConnectorPart &p : h.library.connectorParts) {
            p.viewImage.clear();
            p.viewImageScale = 100;
            p.layoutImage.clear();
        }
    }
    return h;
}

} // namespace tbh::bom
