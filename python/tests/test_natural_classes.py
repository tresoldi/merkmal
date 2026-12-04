"""Natural classes of an inventory and the similarity of Frisch, Pierrehumbert
and Broe (2004)."""

import merkmal
import pytest
from conftest import requires_full_data


@requires_full_data
def test_two_by_two_stops():
    nc = merkmal.NaturalClasses(["p", "b", "t", "d", "p"], system="phoible")
    assert nc.segments == ("p", "b", "t", "d")
    # the whole set, two voicing classes, two place classes, four singletons
    assert len(nc.classes) == 9
    s = nc.similarity("p", "b")
    assert (s.shared, s.only_a, s.only_b) == (2, 2, 2)
    assert s.similarity == pytest.approx(1 / 3)
    assert nc.similarity("p", "d").shared == 1
    assert nc.similarity("t", "t").similarity == 1.0


def test_matrix_is_symmetric_with_unit_diagonal():
    nc = merkmal.NaturalClasses(["i", "e", "a", "o", "u"])
    m = nc.matrix()
    for i in range(len(m)):
        assert m[i][i] == 1.0
        for j in range(len(m)):
            assert m[i][j] == pytest.approx(m[j][i])
            assert 0.0 <= m[i][j] <= 1.0


def test_classes_are_extensions_of_their_features():
    nc = merkmal.NaturalClasses(["p", "t", "k", "m", "n", "s", "a", "i"])
    for members, features in nc.classes:
        assert features
        assert len(set(members)) == len(members)


def test_inventory_dependence():
    small = merkmal.NaturalClasses(["i", "u", "a"])
    large = merkmal.NaturalClasses(["i", "u", "a", "e", "o"])
    assert small.similarity("i", "u") != large.similarity("i", "u")


def test_refusals():
    with pytest.raises(ValueError):
        merkmal.NaturalClasses([])
    with pytest.raises(NotImplementedError, match="str"):  # a cluster is not one segment
        merkmal.NaturalClasses(["p", "str"])
    nc = merkmal.NaturalClasses(["p", "t"])
    with pytest.raises(KeyError):
        nc.similarity("p", "k")
