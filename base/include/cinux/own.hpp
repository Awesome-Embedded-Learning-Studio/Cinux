/**
 * @file    own.hpp
 * @brief   Own: the one pointer that deletes what it holds.
 *
 * Every raw new in this tree once demanded a matching delete on every
 * path out — each early return a chance to leak, each rollback chain a
 * place to forget one. Own closes that whole class: it deletes its
 * object when it goes out of scope, cannot be copied, and hands its
 * hold off only by explicit move or release. Borrowing stays raw
 * pointers, on purpose: a borrow that outlives its owner is a design
 * bug no wrapper can fix, and the code reads clearer when ownership is
 * spelled and borrows are not.
 *
 * @author  Charliechen114514
 * @date    2026-10-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_memory
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace cinux::base {

/**
 * @brief         The sole owner of one heap object or array.
 * @tparam        Stuff   The owned type, T for one object or T[] for an array.
 * @note          Move-only. A default-constructed or moved-from Own holds
 *                nothing. std::unique_ptr selects delete or delete[] for Stuff.
 * @since         0.1.0
 * @ingroup       base_memory
 */
template <typename Stuff>
class Own {
    using Element = std::unique_ptr<Stuff>::element_type;

public:
    /// Holds nothing.
    Own() = default;

    /// Takes hold of one live object or array.
    explicit Own(Element* held) : held_(held) {}

    /// Whether anything is held.
    [[nodiscard]] bool holds() const { return held_ != nullptr; }

    /// Borrows the object or array, or returns null when holding nothing.
    [[nodiscard]] Element* get() const { return held_.get(); }

    /// Hands the hold away permanently.
    [[nodiscard]] Element* release() { return held_.release(); }

    /// Deletes the current hold and takes a new one.
    void reset(Element* fresh = nullptr) { held_.reset(fresh); }

    /// Reaches the owned object.
    Element& operator*() const
        requires(!std::is_unbounded_array_v<Stuff>)
    {
        return *held_;
    }

    /// Reaches the owned object.
    Element* operator->() const
        requires(!std::is_unbounded_array_v<Stuff>)
    {
        return get();
    }

    /// Indexes the owned array.
    Element& operator[](std::size_t index) const
        requires std::is_unbounded_array_v<Stuff>
    {
        return held_[index];
    }

private:
    std::unique_ptr<Stuff> held_;
};

/// A raw pointer deduces a single object. Spell Own<T[]> for arrays.
template <typename Stuff>
explicit Own(Stuff*) -> Own<Stuff>;

/**
 * @brief         Makes one object and hands back its sole owner.
 * @tparam        Stuff   The type to build.
 * @tparam        Args    Constructor argument types.
 * @param[in]     args    Constructor arguments.
 * @return        An Own holding the new object; on a kernel heap
 *                whose new terminates on exhaustion the empty return
 *                never happens, and host builds keep it as the cheap
 *                guard it is.
 * @since         0.1.0
 * @ingroup       base_memory
 */
template <typename Stuff, typename... Args>
[[nodiscard]] Own<Stuff> MakeOwn(Args&&... args) {
    return Own<Stuff>(new Stuff(std::forward<Args>(args)...));
}

/**
 * @brief         Makes one value-initialized array and hands back its owner.
 * @tparam        Stuff   The element type.
 * @param[in]     count   Element count.
 * @return        An Own holding the new array; exhaustion behaves
 *                as the single-object MakeOwn documents.
 * @since         0.1.0
 * @ingroup       base_memory
 */
template <typename Stuff>
[[nodiscard]] Own<Stuff[]> MakeOwnArray(std::size_t count) {
    return Own<Stuff[]>(new Stuff[count]{});
}

}  // namespace cinux::base
