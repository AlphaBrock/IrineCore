#pragma once

#include <map>
#include <set>

namespace IrineInventorySort
{
    // Applies a server-approved slot permutation (TSortSlot[0..nSortCount)) directly
    // to the live slot->item map for slots in [nPartitionBegin, nPartitionEnd).
    //
    // Why this exists:
    // Previously CDnInventory::PrepareSort() cached raw CDnItem* pointers across the
    // CS_SORTINVENTORY -> SC_SORTINVENTORY round-trip. If SC_PICKUP (stacking into an
    // existing slot), SC_REFRESHINVEN, or SC_REMOVEITEM arrived before SC_SORTINVENTORY,
    // CDnCharInventory::InsertItem() / RemoveItem() deleted the old CDnItem* and put a
    // new CDnItem* (or empty slot) at the same slot index. Because server-to-client
    // packets are FIFO-ordered, those mutations happened BEFORE the server executed
    // CDNUserItem::SortInventory(), so the server succeeded and sent ERROR_NONE while
    // the client dereferenced a freed pointer and rejected the sort with MessageBox(5061)
    // ("Unidentified error"), forcefully exiting the client.
    //
    // Applying the permutation directly to live pointers in mapInventory mirrors
    // CDNUserItem::SortInventory() / SortPeriodInventory() without dangling pointers.
    template <typename TItemPtr, typename TSlotEntry, typename TResetSlotFn, typename TPlaceItemFn>
    bool ApplySortPermutation(
        std::map<int, TItemPtr>& mapInventory,
        const TSlotEntry* pSlotInfo,
        int nSortCount,
        int nPartitionBegin,
        int nPartitionEnd,
        TResetSlotFn resetSlot,
        TPlaceItemFn placeItem)
    {
        if (nSortCount < 0 || nPartitionBegin < 0 || nPartitionEnd < nPartitionBegin)
            return false;
        if (nSortCount > 0 && pSlotInfo == NULL)
            return false;

        typedef std::map<int, TItemPtr> InventoryMap;
        InventoryMap mapSorted;
        InventoryMap mapRemaining;
        InventoryMap mapUntouched;

        for (typename InventoryMap::iterator iter = mapInventory.begin(); iter != mapInventory.end(); ++iter)
        {
            if (iter->first < nPartitionBegin || iter->first >= nPartitionEnd)
                mapUntouched[iter->first] = iter->second;
            else
                mapRemaining[iter->first] = iter->second;
        }

        std::set<int> seenCurrentSlots;
        std::set<int> seenNewSlots;

        for (int i = 0; i < nSortCount; ++i)
        {
            int nCurrentSlot = static_cast<int>(pSlotInfo[i].cCurrent);
            int nNewSlot = nPartitionBegin + static_cast<int>(pSlotInfo[i].cNew);

            if (nCurrentSlot < nPartitionBegin || nCurrentSlot >= nPartitionEnd)
                return false;
            if (nNewSlot < nPartitionBegin || nNewSlot >= nPartitionEnd)
                return false;
            if (!seenCurrentSlots.insert(nCurrentSlot).second)
                return false;
            if (!seenNewSlots.insert(nNewSlot).second)
                return false;

            typename InventoryMap::iterator found = mapRemaining.find(nCurrentSlot);
            if (found != mapRemaining.end())
            {
                mapSorted[nNewSlot] = found->second;
                mapRemaining.erase(found);
            }
        }

        // Mirror CDNUserItem::SortInventory(): fail without mutating state if any live
        // item in the sorted partition was not covered by the permutation.
        if (!mapRemaining.empty())
            return false;

        for (typename InventoryMap::iterator iter = mapInventory.begin(); iter != mapInventory.end(); ++iter)
        {
            if (iter->first >= nPartitionBegin && iter->first < nPartitionEnd)
                resetSlot(iter->second);
        }

        mapInventory.clear();

        for (typename InventoryMap::iterator iter = mapUntouched.begin(); iter != mapUntouched.end(); ++iter)
        {
            mapInventory[iter->first] = iter->second;
        }

        for (typename InventoryMap::iterator iter = mapSorted.begin(); iter != mapSorted.end(); ++iter)
        {
            mapInventory[iter->first] = iter->second;
            placeItem(iter->second, iter->first);
        }

        return true;
    }
}
